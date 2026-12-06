#include "backend.h"

static Backend_t this;

bool Backend_Init() 
{
	memset(&this, 0, sizeof(Backend_t));
	this.samplesEmpty = true;
	sg_desc sgDesc = 
	{
		.context = sapp_sgcontext()
	};
	sg_setup(&sgDesc);
	if (!sg_isvalid())
		return (false);
	sgl_setup(&(sgl_desc_t)
	{
		.face_winding = SG_FACEWINDING_CW,
		.max_vertices = 4*64*1024,
	});
	sg_image_desc imgDesc = 
	{
		.width = 320,
		.height = 240,
		.usage = SG_USAGE_DYNAMIC,
		.pixel_format = SG_PIXELFORMAT_RGBA8
	};
	this.screenTexture = sg_make_image(&imgDesc);
	this.samplers[SCREENFILTER_NEAREST] = sg_make_sampler(&(sg_sampler_desc)
	{
		.min_filter = SG_FILTER_NEAREST,
		.mag_filter = SG_FILTER_NEAREST,
	});
	this.samplers[SCREENFILTER_LINEAR] = sg_make_sampler(&(sg_sampler_desc)
	{
		.min_filter = SG_FILTER_LINEAR,
		.mag_filter = SG_FILTER_LINEAR,
	});
	this.pipeline = sgl_make_pipeline(&(sg_pipeline_desc)
	{
		.colors[0].blend = 
		{
			.enabled = true,
			.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA,
			.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
			.op_rgb = SG_BLENDOP_ADD,
			.src_factor_alpha = SG_BLENDFACTOR_ONE,
			.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
			.op_alpha = SG_BLENDOP_ADD
		}
	});
	saudio_setup(&(saudio_desc)
	{
		.sample_rate = OUTPUT_FREQUENCY,
		.num_channels = 2,
		.stream_cb = Backend_AudioCallback,
	});
	saudio_sample_rate();
	saudio_channels();
	this.saveFile = NULL;
	this.emulationSpeed = 1.0f;
	this.controlsEnabled = true;
	this.currButtons = 0;
	this.prevButtons = 0;
	if (!UserSettings_Init()) 
		return (false);
	return (true);
}

void Backend_Cleanup() 
{
	UserSettings_Cleanup();
	saudio_shutdown();
}

void Backend_Update() 
{
	sg_image_data imageData;
	imageData.subimage[0][0].ptr  = PPU_GetPixelBuffer();
	imageData.subimage[0][0].size = 320*240*sizeof(uint32_t);
	sg_update_image(this.screenTexture, &imageData);
	const float width  = sapp_widthf();
	const float height = sapp_heightf();
	const sg_pass_action defaultPass = 
	{
		.colors[0] = 
		{
			.load_action = SG_LOADACTION_CLEAR,
			.store_action = SG_STOREACTION_DONTCARE,
			.clear_value = { 0.0f, 0.0f, 0.0f, 1.0f }
		}
	};
	sg_begin_default_pass(&defaultPass, width, height);
	sgl_defaults();
	sgl_load_pipeline(this.pipeline);
	sgl_enable_texture();
	sgl_texture(this.screenTexture, this.samplers[this.currScreenFilter]);
	sgl_matrix_mode_projection();
	sgl_push_matrix();
	sgl_ortho(0.0f, width, height, 0.0f, -1.0f, 1.0f);
	sgl_begin_quads();
	sgl_c1i(0xffffffff);
	if (this.keepAspectRatio) 
	{
		float outHeight = ((int)(height/240))*240.0f; 
		float outWidth  = outHeight*(4.0f/3.0f); 
		sgl_v2f_t2f(width*0.5f-(outWidth*0.5f), height*0.5f-(outHeight*0.5f), 0.0f, 0.0f);
		sgl_v2f_t2f(width*0.5f+(outWidth*0.5f), height*0.5f-(outHeight*0.5f), 1.0f, 0.0f);
		sgl_v2f_t2f(width*0.5f+(outWidth*0.5f), height*0.5f+(outHeight*0.5f), 1.0f, 1.0f);
		sgl_v2f_t2f(width*0.5f-(outWidth*0.5f), height*0.5f+(outHeight*0.5f), 0.0f, 1.0f);
	}
	else 
	{
		sgl_v2f_t2f(0,      0,      0.0f, 0.0f);
		sgl_v2f_t2f(width,  0,      1.0f, 0.0f);
		sgl_v2f_t2f(width,  height, 1.0f, 1.0f);
		sgl_v2f_t2f(0,      height, 0.0f, 1.0f);
	}
	sgl_end();
	sgl_draw();
	sgl_pop_matrix();
	Backend_RenderLeds();
	sg_end_pass();
	sg_commit();
}

void Backend_GetFileName(const char* path)
{
	if (!path)
		return;
	char* end = (char*)(path + strlen(path));
	while (end != path && (*end) != PATH_CHAR && (*end) != '.')
		end--;
	if (end == path || (*end) != '.')
		end = (char*)(path + strlen(path));
	char* start = end;
	while (start != path && (*start) != PATH_CHAR)
		start--;
	start++;
	int32_t size = (int32_t)(end - start);
	if (size > 256)
		size = 256;
	for (int i = 0; i < size; i++)
		this.title[i] = start[i];
	this.title[255] = '\0';
}

void Backend_WriteSave(void* data, uint32_t size) 
{
	if (!this.saveFile)
		return;
	uint8_t* bytes = (uint8_t*)data;
	for (int32_t i = 0; i < size; i++)
		fputc(bytes[i], this.saveFile);
	uint32_t alignmentSize = (size + 0xf) & ~0xf;
	for (int32_t i = 0; i < (alignmentSize - size); i++)
		fputc(0x00, this.saveFile);
}

void Backend_ReadSave(void* data, uint32_t size) 
{
	if (!this.saveFile)
		return;
	uint8_t* bytes = (uint8_t*)data;
	for (int32_t i = 0; i < size; i++)
		bytes[i] = fgetc(this.saveFile);
	uint32_t alignmentSize = (size + 0xf) & ~0xf;
	for (int32_t i = 0; i < (alignmentSize - size); i++)
		fgetc(this.saveFile);
}

uint32_t crc32(const uint8_t* data, size_t length)
{
	uint32_t crc = 0xFFFFFFFF;
	while (length--)
	{
		crc ^= *data++;
		for (int i = 0; i < 8; i++)
			crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1));
	}
	return (~crc);
}

static uint8_t* g_buffer = NULL;
static uint32_t g_offset = 0;
static uint32_t g_capacity = 0;
static uint32_t g_totalSize = 0;

void writeToBuffer(const void* data, size_t size)
{
	uint32_t alignmentSize = (size + 0xF) & ~0xF;
	uint32_t pad = alignmentSize - size;
	if (g_offset + alignmentSize > g_capacity)
	{
		g_capacity = (g_offset + alignmentSize) * 2;
		g_buffer = realloc(g_buffer, g_capacity);
	}
	memcpy(g_buffer + g_offset, data, size);
	memset(g_buffer + g_offset + size, 0, pad);
	g_offset += alignmentSize;
}

bool readFromBuffer(void* data, size_t size)
{
	uint32_t alignmentSize = (size + 0xF) & ~0xF;
	if (g_offset + alignmentSize > g_totalSize)
		return (false);
	memcpy(data, g_buffer + g_offset, size);
	g_offset += alignmentSize;
	return (true);
}

void Backend_SaveState()
{
	char path[256];
	snprintf(path, 256, "saves/%s.vdream", this.title);
	g_capacity = 1024 * 1024;
	g_buffer = malloc(g_capacity);
	g_offset = 0;
	Bus_SaveState(writeToBuffer);
	CPU_SaveState(writeToBuffer);
	PPU_SaveState(writeToBuffer);
	SPU_SaveState(writeToBuffer);
	VSmile_SaveState(writeToBuffer);
	Controller_SaveState(writeToBuffer);
	DMA_SaveState(writeToBuffer);
	GPIO_SaveState(writeToBuffer);
	Misc_SaveState(writeToBuffer);
	Timers_SaveState(writeToBuffer);
	UART_SaveState(writeToBuffer);
	writeToBuffer(&this.currButtons, sizeof(uint32_t));
	writeToBuffer(&this.prevButtons, sizeof(uint32_t));
	uint32_t crc = crc32(g_buffer, g_offset);
	FILE* f = fopen(path, "wb");
	if (!f)
	{
		free(g_buffer);
		return;
	}
	fwrite(&crc, sizeof(uint32_t), 1, f);
	fwrite(g_buffer, g_offset, 1, f);
	fclose(f);
	free(g_buffer);
}

void Backend_LoadState()
{
	char path[256];
	snprintf(path, 256, "saves/%s.vdream", this.title);
	FILE* f = fopen(path, "rb");
	if (!f)
		return;
	uint32_t storedCRC;
	fread(&storedCRC, sizeof(uint32_t), 1, f);
	fseek(f, 0, SEEK_END);
	g_totalSize = ftell(f) - sizeof(uint32_t);
	fseek(f, sizeof(uint32_t), SEEK_SET);
	g_buffer = malloc(g_totalSize);
	fread(g_buffer, 1, g_totalSize, f);
	fclose(f);
	uint32_t calcCRC = crc32(g_buffer, g_totalSize);
	if (calcCRC != storedCRC)
	{
		free(g_buffer);
		return;
	}
	g_offset = 0;
	Bus_LoadState(readFromBuffer);
	CPU_LoadState(readFromBuffer);
	PPU_LoadState(readFromBuffer);
	SPU_LoadState(readFromBuffer);
	VSmile_LoadState(readFromBuffer);
	Controller_LoadState(readFromBuffer);
	DMA_LoadState(readFromBuffer);
	GPIO_LoadState(readFromBuffer);
	Misc_LoadState(readFromBuffer);
	Timers_LoadState(readFromBuffer);
	UART_LoadState(readFromBuffer);
	readFromBuffer(&this.currButtons, sizeof(uint32_t));
	readFromBuffer(&this.prevButtons, sizeof(uint32_t));
	free(g_buffer);
}

float Backend_GetSpeed() 
{
	return (this.emulationSpeed);
}

void Backend_SetSpeed(float newSpeed) 
{
	this.emulationSpeed = newSpeed;
}

void Backend_SetControlsEnable(bool isEnabled) 
{
	this.controlsEnabled = isEnabled;
}

uint32_t* Backend_GetScanlinePointer(uint16_t scanlineNum) 
{
	return (PPU_GetPixelBuffer() + (320*scanlineNum));
}

bool Backend_RenderScanline() 
{
	return (!this.oscilloscopeEnabled);
}

bool Backend_GetInput() 
{
	return (true);
}

uint32_t Backend_GetChangedButtons() 
{
  return (this.currButtons ^ this.prevButtons);
}

uint8_t Backend_SetLedStates(uint8_t state) 
{
	this.currLed = state;
	return (this.currLed);
}

void Backend_RenderLeds() 
{
	if (!this.showLeds)
		return;
	uint8_t alpha = 128;
	if (this.currLed & (1 << LED_RED))
		Backend_SetDrawColor(255, 0, 0, alpha);
	else
		Backend_SetDrawColor(0, 0, 0, alpha);
	Backend_DrawCircle(16, 224, 10);
	if (this.currLed & (1 << LED_YELLOW))
		Backend_SetDrawColor(255, 255, 0, alpha);
	else
		Backend_SetDrawColor(0, 0, 0, alpha);
	Backend_DrawCircle(46, 224, 10);
	if (this.currLed & (1 << LED_BLUE))
		Backend_SetDrawColor(0, 0, 255, alpha);
	else
		Backend_SetDrawColor(0, 0, 0, alpha);
	Backend_DrawCircle(76, 224, 10);
	if (this.currLed & (1 << LED_GREEN))
		Backend_SetDrawColor(0, 255, 0, alpha);
	else
		Backend_SetDrawColor(0, 0, 0, alpha);
	Backend_DrawCircle(106, 224, 10);
}

void Backend_ShowLeds(bool shouldShowLeds) 
{
	this.showLeds = shouldShowLeds;
}

void Backend_PushAudioSample(float leftSample, float rightSample) 
{
	if (!this.samplesEmpty && this.sampleHead == this.sampleTail)
		return;
	this.sampleBuffer[this.sampleHead++] = leftSample;
	this.sampleHead %= MAX_SAMPLES;
	this.sampleBuffer[this.sampleHead++] = rightSample;
	this.sampleHead %= MAX_SAMPLES;
	this.samplesEmpty = false;
}

void Backend_AudioCallback(float* buffer, int numFrames, int numChannels) 
{
	if (numChannels != 2)
		return;
	if (VSmile_GetPaused()) 
	{
		for (int i = 0; i < numFrames; i++) 
		{
			buffer[(i<<1)  ] = 0.0f;
			buffer[(i<<1)+1] = 0.0f;
		}
	}
	else 
	{
		for (int i = 0; i < numFrames; i++) 
		{
			if (!this.samplesEmpty) 
			{
				this.filterL = (this.filterL + this.sampleBuffer[this.sampleTail++]) * 0.5f;
				this.sampleTail %= MAX_SAMPLES;
				this.samplesEmpty = (this.sampleHead == this.sampleTail);
			} 
			else
				this.filterL *= 0.5f;
			if (!this.samplesEmpty) 
			{
				this.filterR = (this.filterR + this.sampleBuffer[this.sampleTail++]) * 0.5f;
				this.sampleTail %= MAX_SAMPLES;
				this.samplesEmpty = (this.sampleHead == this.sampleTail);
			} 
			else
				this.filterR *= 0.5f;
			buffer[(i<<1)  ] = this.filterL * 2.0f;
			buffer[(i<<1)+1] = this.filterR * 2.0f;
		}
	}
}

static const uint16_t channelColors[] =
{
  0x7c00, 0x83e0, 0x001f, 0xffe0,
  0x7c1f, 0x83ff, 0xfe24, 0xffff,
  0x7c00, 0x83e0, 0x001f, 0xffe0,
  0x7c1f, 0x83ff, 0xfe24, 0xffff
};

void Backend_PushOscilloscopeSample(uint8_t ch, int16_t sample) 
{
	if (!this.oscilloscopeEnabled)
		return;
	sample = sample / 1200;
	if (this.currSampleX[ch] % 10 == 0) 
	{
		int32_t x = (ch & 0x3) * 80;
		int32_t y = ((ch >> 2) * 60) + 30;
		x += (this.currSampleX[ch] / 10);
		int32_t start, end;
		if (sample > this.prevSample[ch]) 
		{
			start = this.prevSample[ch];
			end = sample;
		}
		else if (sample < this.prevSample[ch])
		{
			start = sample;
			end = this.prevSample[ch];
		}
		else
		{
			start = sample;
			end = sample+1;
		}
		Backend_SetDrawColor32(RGB5A1_TO_RGBA8(channelColors[ch]));
		for (int32_t i = start; i < end; i++)
			Backend_SetPixel(x, y+i);
		this.prevSample[ch] = sample;
	}
	this.currSampleX[ch]++;
}

bool Backend_GetOscilloscopeEnabled() 
{
	return (this.oscilloscopeEnabled);
}

void Backend_SetOscilloscopeEnabled(bool shouldShow) 
{
	this.oscilloscopeEnabled = shouldShow;
}

void Backend_SetScreenFilter(uint8_t filterMode) 
{
	this.currScreenFilter = filterMode;
}

void Backend_HandleInput(int32_t keycode, int32_t eventType) 
{
	if (eventType == SAPP_EVENTTYPE_KEY_DOWN) 
	{
		switch (keycode) 
		{
			case SAPP_KEYCODE_ESCAPE:
				sapp_request_quit();
				break;
			case SAPP_KEYCODE_F: 
				sapp_toggle_fullscreen();
				break;
			case SAPP_KEYCODE_R:
				VSmile_Reset();
				break;
			case SAPP_KEYCODE_P:
				VSmile_SetPause(!VSmile_GetPaused());
				break;
			case SAPP_KEYCODE_COMMA:
				if (this.title[0])
					Backend_SaveState();
				break;
			case SAPP_KEYCODE_PERIOD:
				if (this.title[0])
					Backend_LoadState();
				break;
		}
	}
}

void Backend_UpdateButtonMapping(const char* buttonName, char* mappingText, uint32_t mappingLen) {}

void Backend_SetDrawColor(uint8_t r, uint8_t g, uint8_t b, uint8_t a) 
{
	this.drawColor = (a << 24) | (b << 16) | (g << 8) | r;
}

void Backend_SetDrawColor32(uint32_t color) 
{
	this.drawColor = color;
}

void Backend_SetPixel(int32_t x, int32_t y) {}

void Backend_DrawCircle(int32_t x, int32_t y, uint32_t radius) 
{
	int32_t offsetx, offsety, d;
	offsetx = 0;
	offsety = radius;
	d = radius - 1;
	while (offsety >= offsetx) 
	{
		Backend_SetPixel(x + offsetx, y + offsety);
		Backend_SetPixel(x + offsety, y + offsetx);
		Backend_SetPixel(x - offsetx, y + offsety);
		Backend_SetPixel(x - offsety, y + offsetx);
		Backend_SetPixel(x + offsetx, y - offsety);
		Backend_SetPixel(x + offsety, y - offsetx);
		Backend_SetPixel(x - offsetx, y - offsety);
		Backend_SetPixel(x - offsety, y - offsetx);
		if (d >= 2*offsetx) 
		{
		  d -= 2*offsetx + 1;
		  offsetx += 1;
		} 
		else if (d < 2 * (radius - offsety)) 
		{
		  d += 2 * offsety - 1;
		  offsety -= 1;
		} 
		else 
		{
		  d += 2 * (offsety - offsetx -1);
		  offsety -= 1;
		  offsetx += 1;
		}
	}
}

void Backend_DrawText(int32_t x, int32_t y, const char* text, ...) 
{
	if (!text)
		return;
	char buffer[256];
	va_list args;
	va_start(args, text);
	vsnprintf(buffer, sizeof(buffer), text, args);
	va_end(args);
	buffer[255] = '\0';
	size_t len = strlen(buffer);
	for(int32_t i = 0 ; i < len; i++) 
	{
		Backend_DrawChar(x, y, buffer[i]);
		x += 11;
	}
}

void Backend_DrawChar(int32_t x, int32_t y, char c) 
{
	char p;
	for(int32_t i = 0; i < 11; i++)
		for(int32_t j = 0; j < 17; j++) 
		{
			if (p == ' ')
				Backend_SetDrawColor(0xff, 0xff, 0xff, 0xff);
			else
				Backend_SetDrawColor(0x00, 0x00, 0x00, 0x80);

			Backend_SetPixel(x+i, y+j);
		}
}

void Backend_SetKeepAspectRatio(bool keepAR) 
{
  this.keepAspectRatio = keepAR;
}
