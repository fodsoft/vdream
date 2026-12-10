// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "gpu_ge.h"

#if !defined(VDREAM_VULKAN) || defined(__EMSCRIPTEN__)

const GpuGeBackend* GpuVk_Backend(void)
{
	return NULL;
}

#else

#	define VK_NO_PROTOTYPES
#	include "gpu_cmd.h"
#	include "log.h"
#	include <stdio.h>
#	include <vulkan/vulkan.h>
#	ifndef _WIN32
#		include <dlfcn.h>
#	endif
#	include "gpu_vk_spv.h"

/* Vulkan back end of the graphics engine's finer pass (see gpu_ge.h), doing what gpu_gl.c and
 * gpu_d3d11.c do: the same targets, the same shader maths (shaders/vk_*), the same order of work.
 * The loader (vulkan-1.dll, libvulkan.so.1) is opened when the renderer is chosen and no Vulkan
 * symbol is linked, so a machine without a driver just cannot select it.
 *
 * Things worth knowing when reading it:
 *  - every image stays in VK_IMAGE_LAYOUT_GENERAL: there is one queue and one pass kind, and no
 *    layout transition to get wrong is worth the little a driver gains from the optimal ones;
 *  - work is recorded into one command buffer that is submitted and waited for after every batch
 *    of queued commands (the flush hook), which is also when the upload ring starts over;
 *  - the constants are a dynamic uniform buffer slice (144 bytes is over the 128 every device
 *    must give to push constants);
 *  - the pixel (x, y) is the texel (x, y), and Vulkan's clip space already has +y downwards, so
 *    unlike the Direct3D shaders these do not negate y. */

#	define VK_MAX_ADAPTERS 16
#	define SHADER_RECT 0
#	define SHADER_TRI 1
#	define SHADER_SPRITE 2
#	define DEPTH_VARIANTS 7

/* The layout of the uniform block in shaders/vk_ubo.glsl (std140), 16 bytes a row. */
typedef struct
{
	float rect[4];
	float dim[2];
	uint32_t color;
	float depth;
	int32_t wm, hm, scale, blendOn;
	uint32_t blendK;
	int32_t needDst, filter, textured;
	int32_t litFog, fog;
	float fs, fe;
	uint32_t fogCol;
	int32_t a4444, k, smooth;
	int32_t org[2], uv[2];
	int32_t size[2];
	int32_t tint;
	uint32_t cw;
	int32_t t4444, da;
	uint32_t flat;
	float sz;
} Cb;

typedef char CbSizeCheck[sizeof(Cb) == 144 ? 1 : -1];

/* ---- the loader ------------------------------------------------------------------------- */

#	define VK_GLOBAL_FNS(X) X(CreateInstance)

#	define VK_INSTANCE_FNS(X)                                                                                         \
		X(DestroyInstance)                                                                                             \
		X(EnumeratePhysicalDevices)                                                                                    \
		X(GetPhysicalDeviceProperties)                                                                                 \
		X(GetPhysicalDeviceFormatProperties)                                                                           \
		X(GetPhysicalDeviceMemoryProperties)                                                                           \
		X(GetPhysicalDeviceQueueFamilyProperties)                                                                      \
		X(CreateDevice)                                                                                                \
		X(GetDeviceProcAddr)

#	define VK_DEVICE_FNS(X)                                                                                           \
		X(DestroyDevice)                                                                                               \
		X(GetDeviceQueue)                                                                                              \
		X(QueueSubmit)                                                                                                 \
		X(DeviceWaitIdle)                                                                                              \
		X(CreateCommandPool)                                                                                           \
		X(DestroyCommandPool)                                                                                          \
		X(AllocateCommandBuffers)                                                                                      \
		X(BeginCommandBuffer)                                                                                          \
		X(EndCommandBuffer)                                                                                            \
		X(ResetCommandBuffer)                                                                                          \
		X(CreateFence)                                                                                                 \
		X(DestroyFence)                                                                                                \
		X(WaitForFences)                                                                                               \
		X(ResetFences)                                                                                                 \
		X(CreateImage)                                                                                                 \
		X(DestroyImage)                                                                                                \
		X(GetImageMemoryRequirements)                                                                                  \
		X(AllocateMemory)                                                                                              \
		X(FreeMemory)                                                                                                  \
		X(BindImageMemory)                                                                                             \
		X(MapMemory)                                                                                                   \
		X(UnmapMemory)                                                                                                 \
		X(InvalidateMappedMemoryRanges)                                                                                \
		X(CreateBuffer)                                                                                                \
		X(DestroyBuffer)                                                                                               \
		X(GetBufferMemoryRequirements)                                                                                 \
		X(BindBufferMemory)                                                                                            \
		X(CreateImageView)                                                                                             \
		X(DestroyImageView)                                                                                            \
		X(CreateRenderPass)                                                                                            \
		X(DestroyRenderPass)                                                                                           \
		X(CreateFramebuffer)                                                                                           \
		X(DestroyFramebuffer)                                                                                          \
		X(CreateShaderModule)                                                                                          \
		X(DestroyShaderModule)                                                                                         \
		X(CreateDescriptorSetLayout)                                                                                   \
		X(DestroyDescriptorSetLayout)                                                                                  \
		X(CreatePipelineLayout)                                                                                        \
		X(DestroyPipelineLayout)                                                                                       \
		X(CreateDescriptorPool)                                                                                        \
		X(DestroyDescriptorPool)                                                                                       \
		X(AllocateDescriptorSets)                                                                                      \
		X(UpdateDescriptorSets)                                                                                        \
		X(CreateGraphicsPipelines)                                                                                     \
		X(DestroyPipeline)                                                                                             \
		X(CmdPipelineBarrier)                                                                                          \
		X(CmdCopyImage)                                                                                                \
		X(CmdCopyBufferToImage)                                                                                        \
		X(CmdCopyImageToBuffer)                                                                                        \
		X(CmdClearColorImage)                                                                                          \
		X(CmdClearDepthStencilImage)                                                                                   \
		X(CmdBeginRenderPass)                                                                                          \
		X(CmdEndRenderPass)                                                                                            \
		X(CmdBindPipeline)                                                                                             \
		X(CmdBindDescriptorSets)                                                                                       \
		X(CmdBindVertexBuffers)                                                                                        \
		X(CmdSetViewport)                                                                                              \
		X(CmdSetScissor)                                                                                               \
		X(CmdDraw)

typedef struct
{
	PFN_vkGetInstanceProcAddr GetInstanceProcAddr;
#	define VK_DECL(n) PFN_vk##n n;
	VK_GLOBAL_FNS(VK_DECL)
	VK_INSTANCE_FNS(VK_DECL)
	VK_DEVICE_FNS(VK_DECL)
#	undef VK_DECL
} VkFns;

static VkFns vk;
static void* s_lib;

static void* LibSym(const char* name)
{
#	ifdef _WIN32
	return (void*)GetProcAddress((HMODULE)s_lib, name);
#	else
	return dlsym(s_lib, name);
#	endif
}

static bool LoadLoader(void)
{
	if (vk.GetInstanceProcAddr)
		return true;
#	ifdef _WIN32
	s_lib = (void*)LoadLibraryA("vulkan-1.dll");
#	else
	s_lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
	if (!s_lib)
		s_lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
#	endif
	if (!s_lib)
		return false;
	vk.GetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)LibSym("vkGetInstanceProcAddr");
	if (!vk.GetInstanceProcAddr)
		return false;
	vk.CreateInstance = (PFN_vkCreateInstance)vk.GetInstanceProcAddr(NULL, "vkCreateInstance");
	return vk.CreateInstance != NULL;
}

static bool MakeInstance(VkInstance* inst)
{
	VkApplicationInfo ai	= {VK_STRUCTURE_TYPE_APPLICATION_INFO};
	VkInstanceCreateInfo ci = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};

	ai.pApplicationName = "V.Dream";
	ai.apiVersion		= VK_API_VERSION_1_0;
	ci.pApplicationInfo = &ai;
	if (vk.CreateInstance(&ci, NULL, inst) != VK_SUCCESS)
		return false;
	return true;
}

static bool LoadInstanceFns(VkInstance inst)
{
	bool ok = true;

#	define VK_LOAD_I(n)                                                                                               \
		vk.n = (PFN_vk##n)vk.GetInstanceProcAddr(inst, "vk" #n);                                                       \
		ok	 = ok && vk.n != NULL;
	VK_INSTANCE_FNS(VK_LOAD_I)
#	undef VK_LOAD_I
	return ok;
}

static bool LoadDeviceFns(VkDevice dev)
{
	bool ok = true;

#	define VK_LOAD_D(n)                                                                                               \
		vk.n = (PFN_vk##n)vk.GetDeviceProcAddr(dev, "vk" #n);                                                          \
		ok	 = ok && vk.n != NULL;
	VK_DEVICE_FNS(VK_LOAD_D)
#	undef VK_LOAD_D
	return ok;
}

/* ---- which cards can run it --------------------------------------------------------------- */

static bool FormatOk(VkPhysicalDevice pd, VkFormat format, VkFormatFeatureFlags need)
{
	VkFormatProperties p;

	vk.GetPhysicalDeviceFormatProperties(pd, format, &p);
	return (p.optimalTilingFeatures & need) == need;
}

static int GraphicsFamily(VkPhysicalDevice pd)
{
	VkQueueFamilyProperties fam[32];
	uint32_t n = 32;

	vk.GetPhysicalDeviceQueueFamilyProperties(pd, &n, fam);
	for (uint32_t i = 0; i < n; i++)
	{
		if (fam[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)
			return (int)i;
	}
	return -1;
}

static bool Suitable(VkPhysicalDevice pd)
{
	const VkFormatFeatureFlags rt = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;

	return GraphicsFamily(pd) >= 0 && FormatOk(pd, VK_FORMAT_R16_UINT, rt) && FormatOk(pd, VK_FORMAT_R8_UINT, rt) &&
		   FormatOk(pd, VK_FORMAT_R8G8B8A8_UINT, VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) &&
		   FormatOk(pd, VK_FORMAT_D32_SFLOAT, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT);
}

/* ---- state ------------------------------------------------------------------------------- */

typedef struct
{
	VkImage image;
	VkDeviceMemory mem;
	VkImageView view;
} Img;

typedef struct
{
	VkBuffer buf;
	VkDeviceMemory mem;
	void* map;
	size_t size;
	bool coherent;
} Buf;

typedef struct
{
	int dim, scale;
	VkInstance inst;
	VkPhysicalDevice pd;
	VkDevice dev;
	VkQueue queue;
	uint32_t family;
	VkPhysicalDeviceMemoryProperties mem;
	uint32_t maxDim; /* largest target side the device takes */
	size_t align;	 /* of everything put in the upload buffer */
	VkCommandPool pool;
	VkCommandBuffer cmd;
	VkFence fence;
	bool recording, inPass, lost;
	int passSlot;
	VkRenderPass pass;
	VkFramebuffer fb[GPUGE_SLOTS];
	Img col[GPUGE_SLOTS], abuf, depth, dstCopy, aCopy, back, dummy;
	Img tex[GPUGE_TEXTURES];
	int texW[GPUGE_TEXTURES], texH[GPUGE_TEXTURES];
	Buf up, rb;
	size_t upOff;
	VkDescriptorSetLayout setLayout;
	VkPipelineLayout layout;
	VkDescriptorPool dpool;
	VkDescriptorSet sets[GPUGE_TEXTURES + 1]; /* the last one has no game texture */
	VkShaderModule vsRect, fsRect, vsTri, fsTri, fsSprite;
	VkPipeline pso[3][2][DEPTH_VARIANTS];
	char device[256];
} Vk;

static Vk G;

static size_t AlignUp(size_t v, size_t a)
{
	return (v + a - 1) / a * a;
}

static int FindMem(uint32_t bits, VkMemoryPropertyFlags want)
{
	for (uint32_t i = 0; i < G.mem.memoryTypeCount; i++)
	{
		if ((bits & (1u << i)) && (G.mem.memoryTypes[i].propertyFlags & want) == want)
			return (int)i;
	}
	return -1;
}

/* ---- memory ------------------------------------------------------------------------------ */

static void FreeImage(Img* im)
{
	if (im->view)
		vk.DestroyImageView(G.dev, im->view, NULL);
	if (im->image)
		vk.DestroyImage(G.dev, im->image, NULL);
	if (im->mem)
		vk.FreeMemory(G.dev, im->mem, NULL);
	memset(im, 0, sizeof(*im));
}

static bool NewImage(Img* im, int w, int h, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect)
{
	VkImageCreateInfo ci	 = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
	VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
	VkMemoryAllocateInfo ai	 = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
	VkMemoryRequirements req;
	int type;

	memset(im, 0, sizeof(*im));
	ci.imageType	 = VK_IMAGE_TYPE_2D;
	ci.format		 = format;
	ci.extent.width	 = (uint32_t)w;
	ci.extent.height = (uint32_t)h;
	ci.extent.depth	 = 1;
	ci.mipLevels	 = 1;
	ci.arrayLayers	 = 1;
	ci.samples		 = VK_SAMPLE_COUNT_1_BIT;
	ci.tiling		 = VK_IMAGE_TILING_OPTIMAL;
	ci.usage		 = usage;
	ci.sharingMode	 = VK_SHARING_MODE_EXCLUSIVE;
	ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if (vk.CreateImage(G.dev, &ci, NULL, &im->image) != VK_SUCCESS)
	{
		im->image = VK_NULL_HANDLE;
		return false;
	}
	vk.GetImageMemoryRequirements(G.dev, im->image, &req);
	type = FindMem(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	if (type < 0)
		type = FindMem(req.memoryTypeBits, 0);
	ai.allocationSize  = req.size;
	ai.memoryTypeIndex = (uint32_t)(type < 0 ? 0 : type);
	if (type < 0 || vk.AllocateMemory(G.dev, &ai, NULL, &im->mem) != VK_SUCCESS)
	{
		im->mem = VK_NULL_HANDLE;
		FreeImage(im);
		return false;
	}
	if (vk.BindImageMemory(G.dev, im->image, im->mem, 0) != VK_SUCCESS)
	{
		FreeImage(im);
		return false;
	}
	vi.image					   = im->image;
	vi.viewType					   = VK_IMAGE_VIEW_TYPE_2D;
	vi.format					   = format;
	vi.subresourceRange.aspectMask = aspect;
	vi.subresourceRange.levelCount = 1;
	vi.subresourceRange.layerCount = 1;
	if (vk.CreateImageView(G.dev, &vi, NULL, &im->view) != VK_SUCCESS)
	{
		im->view = VK_NULL_HANDLE;
		FreeImage(im);
		return false;
	}
	return true;
}

static void FreeBuffer(Buf* b)
{
	if (b->map)
		vk.UnmapMemory(G.dev, b->mem);
	if (b->buf)
		vk.DestroyBuffer(G.dev, b->buf, NULL);
	if (b->mem)
		vk.FreeMemory(G.dev, b->mem, NULL);
	memset(b, 0, sizeof(*b));
}

/* Host visible memory for `usage`; `preferred` is tried first. */
static bool NewBuffer(Buf* b, size_t size, VkBufferUsageFlags usage, VkMemoryPropertyFlags preferred)
{
	VkBufferCreateInfo ci	= {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
	VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
	VkMemoryRequirements req;
	int type;

	memset(b, 0, sizeof(*b));
	ci.size		   = size;
	ci.usage	   = usage;
	ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	if (vk.CreateBuffer(G.dev, &ci, NULL, &b->buf) != VK_SUCCESS)
	{
		b->buf = VK_NULL_HANDLE;
		return false;
	}
	vk.GetBufferMemoryRequirements(G.dev, b->buf, &req);
	type = FindMem(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | preferred);
	if (type < 0)
		type = FindMem(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
	if (type < 0)
	{
		FreeBuffer(b);
		return false;
	}
	ai.allocationSize  = req.size;
	ai.memoryTypeIndex = (uint32_t)type;
	if (vk.AllocateMemory(G.dev, &ai, NULL, &b->mem) != VK_SUCCESS)
	{
		b->mem = VK_NULL_HANDLE;
		FreeBuffer(b);
		return false;
	}
	b->coherent = (G.mem.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
	if (vk.BindBufferMemory(G.dev, b->buf, b->mem, 0) != VK_SUCCESS ||
		vk.MapMemory(G.dev, b->mem, 0, VK_WHOLE_SIZE, 0, &b->map) != VK_SUCCESS)
	{
		b->map = NULL;
		FreeBuffer(b);
		return false;
	}
	b->size = size;
	return true;
}

/* ---- recording -------------------------------------------------------------------------------- */

static VkCommandBuffer Rec(void)
{
	if (!G.recording)
	{
		VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};

		bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
		vk.BeginCommandBuffer(G.cmd, &bi);
		G.recording = true;
	}
	return G.cmd;
}

static void EndPass(void)
{
	if (!G.inPass)
		return;
	vk.CmdEndRenderPass(G.cmd);
	G.inPass = false;
}

/* Everything written so far is visible to everything recorded after. */
static void Barrier(void)
{
	VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};

	mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
	vk.CmdPipelineBarrier(Rec(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0,
						  NULL, 0, NULL);
}

/* Runs what was recorded and waits for it; the upload ring is free again afterwards. */
static void SubmitWait(void)
{
	VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};

	if (!G.recording)
		return;
	EndPass();
	vk.EndCommandBuffer(G.cmd);
	si.commandBufferCount = 1;
	si.pCommandBuffers	  = &G.cmd;
	if (vk.QueueSubmit(G.queue, 1, &si, G.fence) != VK_SUCCESS)
	{
		if (!G.lost)
			Log_Error("Gpu", "Vulkan: the submission failed, the device is lost");
		G.lost = true;
	}
	else
	{
		vk.WaitForFences(G.dev, 1, &G.fence, VK_TRUE, UINT64_MAX);
		vk.ResetFences(G.dev, 1, &G.fence);
	}
	vk.ResetCommandBuffer(G.cmd, 0);
	G.recording = false;
	G.upOff		= 0;
}

static void Transition(const Img* im, VkImageAspectFlags aspect)
{
	VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};

	b.dstAccessMask				  = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
	b.oldLayout					  = VK_IMAGE_LAYOUT_UNDEFINED;
	b.newLayout					  = VK_IMAGE_LAYOUT_GENERAL;
	b.srcQueueFamilyIndex		  = VK_QUEUE_FAMILY_IGNORED;
	b.dstQueueFamilyIndex		  = VK_QUEUE_FAMILY_IGNORED;
	b.image						  = im->image;
	b.subresourceRange.aspectMask = aspect;
	b.subresourceRange.levelCount = 1;
	b.subresourceRange.layerCount = 1;
	vk.CmdPipelineBarrier(Rec(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0,
						  NULL, 1, &b);
}

static void ClearColor(const Img* im, uint32_t value)
{
	VkClearColorValue cv;
	VkImageSubresourceRange range;

	memset(&cv, 0, sizeof(cv));
	memset(&range, 0, sizeof(range));
	cv.uint32[0]	 = value;
	range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	range.levelCount = 1;
	range.layerCount = 1;
	vk.CmdClearColorImage(Rec(), im->image, VK_IMAGE_LAYOUT_GENERAL, &cv, 1, &range);
}

/* ---- the upload ring -------------------------------------------------------------------------- */

static void WriteSet(int i)
{
	VkDescriptorBufferInfo bi;
	VkDescriptorImageInfo ii[4];
	VkWriteDescriptorSet w[5];
	const Img* t = (i < GPUGE_TEXTURES && G.tex[i].view) ? &G.tex[i] : &G.dummy;
	VkImageView views[4];

	views[0] = t->view;
	views[1] = G.dstCopy.view;
	views[2] = G.back.view;
	views[3] = G.aCopy.view;
	memset(w, 0, sizeof(w));
	memset(ii, 0, sizeof(ii));
	bi.buffer			 = G.up.buf;
	bi.offset			 = 0;
	bi.range			 = sizeof(Cb);
	w[0].sType			 = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	w[0].dstSet			 = G.sets[i];
	w[0].dstBinding		 = 0;
	w[0].descriptorCount = 1;
	w[0].descriptorType	 = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
	w[0].pBufferInfo	 = &bi;
	for (int k = 0; k < 4; k++)
	{
		ii[k].imageView			 = views[k];
		ii[k].imageLayout		 = VK_IMAGE_LAYOUT_GENERAL;
		w[k + 1].sType			 = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		w[k + 1].dstSet			 = G.sets[i];
		w[k + 1].dstBinding		 = (uint32_t)(k + 1);
		w[k + 1].descriptorCount = 1;
		w[k + 1].descriptorType	 = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
		w[k + 1].pImageInfo		 = &ii[k];
	}
	vk.UpdateDescriptorSets(G.dev, 5, w, 0, NULL);
}

/* Only valid while nothing recorded refers to the sets (right after SubmitWait). */
static void WriteAllSets(void)
{
	if (!G.dstCopy.view || !G.aCopy.view || !G.back.view || !G.dummy.view || !G.up.buf)
		return;
	for (int i = 0; i <= GPUGE_TEXTURES; i++)
		WriteSet(i);
}

#	define UPLOAD_SIZE ((size_t)64 << 20)

/* `size` bytes of the upload buffer, aligned for any use. When the ring is full the recorded work
 * is run first, so call this before starting a pass, never inside one. */
static bool UploadAlloc(size_t size, size_t* off)
{
	size_t at = AlignUp(G.upOff, G.align);

	if (at + size > G.up.size)
	{
		SubmitWait();
		at = 0;
		if (size > G.up.size)
		{
			size_t want = G.up.size;

			while (want < size)
				want *= 2;
			FreeBuffer(&G.up);
			if (!NewBuffer(&G.up, want,
						   VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
							   VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
						   0))
			{
				Log_Error("Gpu", "Vulkan: no memory for %u bytes of uploads", (unsigned)want);
				G.lost = true;
				return false;
			}
			WriteAllSets();
		}
	}
	G.upOff = at + size;
	*off	= at;
	return true;
}

/* ---- pipelines -------------------------------------------------------------------------------- */

static VkShaderModule MakeModule(const uint32_t* code, size_t bytes)
{
	VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
	VkShaderModule m			= VK_NULL_HANDLE;

	ci.codeSize = bytes;
	ci.pCode	= code;
	if (vk.CreateShaderModule(G.dev, &ci, NULL, &m) != VK_SUCCESS)
		return VK_NULL_HANDLE;
	return m;
}

static bool MakeShaders(void)
{
	G.vsRect   = MakeModule(k_spv_rect_vert, sizeof(k_spv_rect_vert));
	G.fsRect   = MakeModule(k_spv_rect_frag, sizeof(k_spv_rect_frag));
	G.vsTri	   = MakeModule(k_spv_tri_vert, sizeof(k_spv_tri_vert));
	G.fsTri	   = MakeModule(k_spv_tri_frag, sizeof(k_spv_tri_frag));
	G.fsSprite = MakeModule(k_spv_sprite_frag, sizeof(k_spv_sprite_frag));
	return G.vsRect && G.fsRect && G.vsTri && G.fsTri && G.fsSprite;
}

static bool MakeLayouts(void)
{
	VkDescriptorSetLayoutBinding b[5];
	VkDescriptorSetLayoutCreateInfo li = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
	VkPipelineLayoutCreateInfo pl	   = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
	VkDescriptorPoolSize sizes[2];
	VkDescriptorPoolCreateInfo pi  = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
	VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
	VkDescriptorSetLayout layouts[GPUGE_TEXTURES + 1];
	const uint32_t n = GPUGE_TEXTURES + 1;

	memset(b, 0, sizeof(b));
	b[0].binding		 = 0;
	b[0].descriptorType	 = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
	b[0].descriptorCount = 1;
	b[0].stageFlags		 = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
	for (uint32_t i = 1; i < 5; i++)
	{
		b[i].binding		 = i;
		b[i].descriptorType	 = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
		b[i].descriptorCount = 1;
		b[i].stageFlags		 = VK_SHADER_STAGE_FRAGMENT_BIT;
	}
	li.bindingCount = 5;
	li.pBindings	= b;
	if (vk.CreateDescriptorSetLayout(G.dev, &li, NULL, &G.setLayout) != VK_SUCCESS)
		return false;
	pl.setLayoutCount = 1;
	pl.pSetLayouts	  = &G.setLayout;
	if (vk.CreatePipelineLayout(G.dev, &pl, NULL, &G.layout) != VK_SUCCESS)
		return false;
	sizes[0].type			 = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
	sizes[0].descriptorCount = n;
	sizes[1].type			 = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
	sizes[1].descriptorCount = n * 4;
	pi.maxSets				 = n;
	pi.poolSizeCount		 = 2;
	pi.pPoolSizes			 = sizes;
	if (vk.CreateDescriptorPool(G.dev, &pi, NULL, &G.dpool) != VK_SUCCESS)
		return false;
	for (uint32_t i = 0; i < n; i++)
		layouts[i] = G.setLayout;
	ai.descriptorPool	  = G.dpool;
	ai.descriptorSetCount = n;
	ai.pSetLayouts		  = layouts;
	return vk.AllocateDescriptorSets(G.dev, &ai, G.sets) == VK_SUCCESS;
}

static bool MakeRenderPass(void)
{
	VkAttachmentDescription at[3];
	VkAttachmentReference cr[2], dr;
	VkSubpassDescription sp;
	VkSubpassDependency dep[2];
	VkRenderPassCreateInfo ci = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
	const VkFormat formats[3] = {VK_FORMAT_R16_UINT, VK_FORMAT_R8_UINT, VK_FORMAT_D32_SFLOAT};

	memset(at, 0, sizeof(at));
	for (int i = 0; i < 3; i++)
	{
		at[i].format		 = formats[i];
		at[i].samples		 = VK_SAMPLE_COUNT_1_BIT;
		at[i].loadOp		 = VK_ATTACHMENT_LOAD_OP_LOAD;
		at[i].storeOp		 = VK_ATTACHMENT_STORE_OP_STORE;
		at[i].stencilLoadOp	 = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		at[i].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		at[i].initialLayout	 = VK_IMAGE_LAYOUT_GENERAL;
		at[i].finalLayout	 = VK_IMAGE_LAYOUT_GENERAL;
	}
	cr[0].attachment = 0;
	cr[0].layout	 = VK_IMAGE_LAYOUT_GENERAL;
	cr[1].attachment = 1;
	cr[1].layout	 = VK_IMAGE_LAYOUT_GENERAL;
	dr.attachment	 = 2;
	dr.layout		 = VK_IMAGE_LAYOUT_GENERAL;
	memset(&sp, 0, sizeof(sp));
	sp.pipelineBindPoint	   = VK_PIPELINE_BIND_POINT_GRAPHICS;
	sp.colorAttachmentCount	   = 2;
	sp.pColorAttachments	   = cr;
	sp.pDepthStencilAttachment = &dr;
	memset(dep, 0, sizeof(dep));
	dep[0].srcSubpass = VK_SUBPASS_EXTERNAL;
	dep[0].dstSubpass = 0;
	dep[1].srcSubpass = 0;
	dep[1].dstSubpass = VK_SUBPASS_EXTERNAL;
	for (int i = 0; i < 2; i++)
	{
		dep[i].srcStageMask	 = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
		dep[i].dstStageMask	 = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
		dep[i].srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
		dep[i].dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
	}
	ci.attachmentCount = 3;
	ci.pAttachments	   = at;
	ci.subpassCount	   = 1;
	ci.pSubpasses	   = &sp;
	ci.dependencyCount = 2;
	ci.pDependencies   = dep;
	return vk.CreateRenderPass(G.dev, &ci, NULL, &G.pass) == VK_SUCCESS;
}

/* depthIdx: 0 test and write off, else 1 + 2 * func + write, func 0 less, 1 less or equal, 2 always. */
static int DepthIdx(bool test, int func, bool write)
{
	return test ? 1 + 2 * func + (write ? 1 : 0) : 0;
}

static VkPipeline MakePipeline(int shader, int colorWrite, int depthIdx)
{
	static const VkCompareOp funcs[3] = {VK_COMPARE_OP_LESS, VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_ALWAYS};
	VkPipelineShaderStageCreateInfo st[2];
	VkVertexInputBindingDescription bind;
	VkVertexInputAttributeDescription attr[8];
	VkPipelineVertexInputStateCreateInfo vi	  = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
	VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
	VkPipelineViewportStateCreateInfo vp	  = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
	VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
	VkPipelineMultisampleStateCreateInfo ms	  = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
	VkPipelineDepthStencilStateCreateInfo ds  = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
	VkPipelineColorBlendAttachmentState cba[2];
	VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
	VkDynamicState dyn[2]				   = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
	VkPipelineDynamicStateCreateInfo dy	   = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
	VkGraphicsPipelineCreateInfo gp		   = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
	VkPipeline p						   = VK_NULL_HANDLE;
	int func							   = depthIdx ? (depthIdx - 1) / 2 : 2;

	memset(st, 0, sizeof(st));
	st[0].sType	 = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	st[0].stage	 = VK_SHADER_STAGE_VERTEX_BIT;
	st[0].module = shader == SHADER_TRI ? G.vsTri : G.vsRect;
	st[0].pName	 = "main";
	st[1].sType	 = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	st[1].stage	 = VK_SHADER_STAGE_FRAGMENT_BIT;
	st[1].module = shader == SHADER_RECT ? G.fsRect : (shader == SHADER_TRI ? G.fsTri : G.fsSprite);
	st[1].pName	 = "main";

	bind.binding   = 0;
	bind.stride	   = GPUGE_TRI_FLOATS * sizeof(float);
	bind.inputRate = VK_VERTEX_INPUT_RATE_INSTANCE;
	for (uint32_t i = 0; i < 8; i++)
	{
		attr[i].location = i;
		attr[i].binding	 = 0;
		attr[i].format	 = VK_FORMAT_R32G32B32A32_SFLOAT;
		attr[i].offset	 = i * 16;
	}
	if (shader == SHADER_TRI)
	{
		vi.vertexBindingDescriptionCount   = 1;
		vi.pVertexBindingDescriptions	   = &bind;
		vi.vertexAttributeDescriptionCount = 8;
		vi.pVertexAttributeDescriptions	   = attr;
	}
	ia.topology				= VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
	vp.viewportCount		= 1;
	vp.scissorCount			= 1;
	rs.polygonMode			= VK_POLYGON_MODE_FILL;
	rs.cullMode				= VK_CULL_MODE_NONE;
	rs.frontFace			= VK_FRONT_FACE_COUNTER_CLOCKWISE;
	rs.lineWidth			= 1.0f;
	ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
	ds.depthTestEnable		= depthIdx != 0 ? VK_TRUE : VK_FALSE;
	ds.depthWriteEnable		= (depthIdx != 0 && ((depthIdx - 1) & 1)) ? VK_TRUE : VK_FALSE;
	ds.depthCompareOp		= funcs[func];
	memset(cba, 0, sizeof(cba));
	for (int i = 0; i < 2; i++)
	{
		cba[i].colorWriteMask = colorWrite ? (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
											  VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT)
										   : 0;
	}
	cb.attachmentCount	 = 2;
	cb.pAttachments		 = cba;
	dy.dynamicStateCount = 2;
	dy.pDynamicStates	 = dyn;

	gp.stageCount		   = 2;
	gp.pStages			   = st;
	gp.pVertexInputState   = &vi;
	gp.pInputAssemblyState = &ia;
	gp.pViewportState	   = &vp;
	gp.pRasterizationState = &rs;
	gp.pMultisampleState   = &ms;
	gp.pDepthStencilState  = &ds;
	gp.pColorBlendState	   = &cb;
	gp.pDynamicState	   = &dy;
	gp.layout			   = G.layout;
	gp.renderPass		   = G.pass;
	gp.subpass			   = 0;
	if (vk.CreateGraphicsPipelines(G.dev, VK_NULL_HANDLE, 1, &gp, NULL, &p) != VK_SUCCESS)
	{
		Log_Error("Gpu", "Vulkan: a pipeline could not be made (shader %d)", shader);
		return VK_NULL_HANDLE;
	}
	return p;
}

static VkPipeline GetPipeline(int shader, int colorWrite, int depthIdx)
{
	VkPipeline* p = &G.pso[shader][colorWrite ? 1 : 0][depthIdx];

	if (!*p)
		*p = MakePipeline(shader, colorWrite, depthIdx);
	return *p;
}

/* ---- targets --------------------------------------------------------------------------------- */

static void FreeTargets(void)
{
	if (G.dev)
		vk.DeviceWaitIdle(G.dev);
	for (int i = 0; i < GPUGE_SLOTS; i++)
	{
		if (G.fb[i])
			vk.DestroyFramebuffer(G.dev, G.fb[i], NULL);
		G.fb[i] = VK_NULL_HANDLE;
		FreeImage(&G.col[i]);
	}
	FreeImage(&G.abuf);
	FreeImage(&G.depth);
	FreeImage(&G.dstCopy);
	FreeImage(&G.aCopy);
	FreeBuffer(&G.rb);
	G.inPass = false;
}

static bool MakeTargets(int scale)
{
	const int dim = 1024 * scale;
	const VkImageUsageFlags rt =
		VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
	const VkImageUsageFlags sampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
	bool ok;

	if (G.lost)
		return false;
	if ((uint32_t)dim > G.maxDim)
	{
		Log_Warn("Gpu", "Vulkan: x%d needs %d pixel targets, the device stops at %u", scale, dim, G.maxDim);
		return false;
	}
	SubmitWait();
	FreeTargets();
	G.scale = scale;
	G.dim	= dim;
	ok		= NewImage(&G.abuf, dim, dim, VK_FORMAT_R8_UINT, rt, VK_IMAGE_ASPECT_COLOR_BIT) &&
		 NewImage(&G.depth, dim, dim, VK_FORMAT_D32_SFLOAT,
				  VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
				  VK_IMAGE_ASPECT_DEPTH_BIT) &&
		 NewImage(&G.dstCopy, dim, dim, VK_FORMAT_R16_UINT, sampled, VK_IMAGE_ASPECT_COLOR_BIT) &&
		 NewImage(&G.aCopy, dim, dim, VK_FORMAT_R8_UINT, sampled, VK_IMAGE_ASPECT_COLOR_BIT) &&
		 NewBuffer(&G.rb, (size_t)dim * (size_t)dim * 2, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
				   VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
	for (int i = 0; i < GPUGE_SLOTS && ok; i++)
		ok = NewImage(&G.col[i], dim, dim, VK_FORMAT_R16_UINT, rt, VK_IMAGE_ASPECT_COLOR_BIT);
	for (int i = 0; i < GPUGE_SLOTS && ok; i++)
	{
		VkImageView at[3]		   = {G.col[i].view, G.abuf.view, G.depth.view};
		VkFramebufferCreateInfo fi = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};

		fi.renderPass	   = G.pass;
		fi.attachmentCount = 3;
		fi.pAttachments	   = at;
		fi.width		   = (uint32_t)dim;
		fi.height		   = (uint32_t)dim;
		fi.layers		   = 1;
		ok				   = vk.CreateFramebuffer(G.dev, &fi, NULL, &G.fb[i]) == VK_SUCCESS;
		if (!ok)
			G.fb[i] = VK_NULL_HANDLE;
	}
	if (!ok)
	{
		Log_Error("Gpu", "Vulkan: no memory for the targets of x%d", scale);
		FreeTargets();
		return false;
	}
	for (int i = 0; i < GPUGE_SLOTS; i++)
		Transition(&G.col[i], VK_IMAGE_ASPECT_COLOR_BIT);
	Transition(&G.abuf, VK_IMAGE_ASPECT_COLOR_BIT);
	Transition(&G.depth, VK_IMAGE_ASPECT_DEPTH_BIT);
	Transition(&G.dstCopy, VK_IMAGE_ASPECT_COLOR_BIT);
	Transition(&G.aCopy, VK_IMAGE_ASPECT_COLOR_BIT);
	for (int i = 0; i < GPUGE_SLOTS; i++)
		ClearColor(&G.col[i], 0x8000u);
	ClearColor(&G.abuf, 0);
	ClearColor(&G.dstCopy, 0);
	ClearColor(&G.aCopy, 0);
	{
		VkClearDepthStencilValue dv = {1.0f, 0};
		VkImageSubresourceRange range;

		memset(&range, 0, sizeof(range));
		range.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
		range.levelCount = 1;
		range.layerCount = 1;
		vk.CmdClearDepthStencilImage(Rec(), G.depth.image, VK_IMAGE_LAYOUT_GENERAL, &dv, 1, &range);
	}
	SubmitWait();
	WriteAllSets();
	return !G.lost;
}

static void ClearSlotVk(int slot)
{
	if (G.lost || !G.col[slot].image)
		return;
	EndPass();
	ClearColor(&G.col[slot], 0x8000u);
	Barrier();
}

static void ClearPlanesVk(void)
{
	VkClearDepthStencilValue dv = {1.0f, 0};
	VkImageSubresourceRange range;

	if (G.lost || !G.abuf.image)
		return;
	EndPass();
	memset(&range, 0, sizeof(range));
	range.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
	range.levelCount = 1;
	range.layerCount = 1;
	ClearColor(&G.abuf, 0);
	vk.CmdClearDepthStencilImage(Rec(), G.depth.image, VK_IMAGE_LAYOUT_GENERAL, &dv, 1, &range);
	Barrier();
}

/* ---- drawing -------------------------------------------------------------------------------- */

static void StartPass(int slot)
{
	VkRenderPassBeginInfo bi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
	VkViewport vp;
	VkCommandBuffer cmd;

	if (G.inPass && G.passSlot == slot)
		return;
	EndPass();
	cmd							= Rec();
	bi.renderPass				= G.pass;
	bi.framebuffer				= G.fb[slot];
	bi.renderArea.extent.width	= (uint32_t)G.dim;
	bi.renderArea.extent.height = (uint32_t)G.dim;
	vk.CmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
	vp.x		= 0.0f;
	vp.y		= 0.0f;
	vp.width	= (float)G.dim;
	vp.height	= (float)G.dim;
	vp.minDepth = 0.0f;
	vp.maxDepth = 1.0f;
	vk.CmdSetViewport(cmd, 0, 1, &vp);
	G.inPass   = true;
	G.passSlot = slot;
}

static void SetScissor(int top)
{
	VkRect2D r;

	if (top < 0)
		top = 0;
	if (top > G.dim)
		top = G.dim;
	r.offset.x		= 0;
	r.offset.y		= top;
	r.extent.width	= (uint32_t)G.dim;
	r.extent.height = (uint32_t)(G.dim - top);
	vk.CmdSetScissor(G.cmd, 0, 1, &r);
}

typedef struct
{
	int x0, y0, x1, y1;
	bool alphaToo;
} CopyBox;

/* The pixels about to be blended onto, copied to where the shader can read them. */
static void CopyRegion(int slot, const CopyBox* box)
{
	VkImageCopy rg;
	VkCommandBuffer cmd;
	int x0 = box->x0, y0 = box->y0, x1 = box->x1, y1 = box->y1;

	if (x0 < 0)
		x0 = 0;
	if (y0 < 0)
		y0 = 0;
	if (x1 > G.dim)
		x1 = G.dim;
	if (y1 > G.dim)
		y1 = G.dim;
	if (x1 <= x0 || y1 <= y0)
		return;
	EndPass();
	cmd = Rec();
	memset(&rg, 0, sizeof(rg));
	rg.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	rg.srcSubresource.layerCount = 1;
	rg.dstSubresource			 = rg.srcSubresource;
	rg.srcOffset.x				 = x0;
	rg.srcOffset.y				 = y0;
	rg.dstOffset				 = rg.srcOffset;
	rg.extent.width				 = (uint32_t)(x1 - x0);
	rg.extent.height			 = (uint32_t)(y1 - y0);
	rg.extent.depth				 = 1;
	vk.CmdCopyImage(cmd, G.col[slot].image, VK_IMAGE_LAYOUT_GENERAL, G.dstCopy.image, VK_IMAGE_LAYOUT_GENERAL, 1, &rg);
	if (box->alphaToo)
		vk.CmdCopyImage(cmd, G.abuf.image, VK_IMAGE_LAYOUT_GENERAL, G.aCopy.image, VK_IMAGE_LAYOUT_GENERAL, 1, &rg);
	Barrier();
}

static void BindDraw(int shader, int colorWrite, int depthIdx, int tex, size_t cbOff)
{
	VkCommandBuffer cmd = G.cmd;
	VkPipeline p		= GetPipeline(shader, colorWrite, depthIdx);
	uint32_t dyn		= (uint32_t)cbOff;
	int set				= (tex >= 0 && tex < GPUGE_TEXTURES) ? tex : GPUGE_TEXTURES;

	if (!p)
		return;
	vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
	vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, G.layout, 0, 1, &G.sets[set], 1, &dyn);
}

/* One rectangle: the Cb says where and with what. */
static void DrawQuad(int shader, int colorWrite, int depthIdx, int slot, int top, int tex, const Cb* cb,
					 const CopyBox* copy)
{
	size_t off;
	VkPipeline p;

	if (G.lost || !G.col[slot].image || !UploadAlloc(sizeof(Cb), &off))
		return;
	memcpy((uint8_t*)G.up.map + off, cb, sizeof(Cb));
	if (copy)
		CopyRegion(slot, copy);
	StartPass(slot);
	SetScissor(top);
	p = GetPipeline(shader, colorWrite, depthIdx);
	if (!p)
		return;
	BindDraw(shader, colorWrite, depthIdx, tex, off);
	vk.CmdDraw(G.cmd, 4, 1, 0, 0);
}

static void DoFill(const GpuFill* f)
{
	Cb cb;

	if (f->x1 <= f->x0 || f->y1 <= f->y0)
		return;
	memset(&cb, 0, sizeof(cb));
	cb.rect[0] = (float)f->x0;
	cb.rect[1] = (float)f->y0;
	cb.rect[2] = (float)f->x1;
	cb.rect[3] = (float)f->y1;
	cb.dim[0]  = (float)G.dim;
	cb.dim[1]  = (float)G.dim;
	cb.color   = f->color & 0xFFFFu;
	cb.depth   = 1e30f;
	DrawQuad(SHADER_RECT, 1, DepthIdx(true, 2, true), f->slot, f->top, -1, &cb, NULL);
}

static void DoDepthFill(int x0, int y0, int x1, int y1, float depth)
{
	Cb cb;

	if (x1 <= x0 || y1 <= y0)
		return;
	memset(&cb, 0, sizeof(cb));
	cb.rect[0] = (float)x0;
	cb.rect[1] = (float)y0;
	cb.rect[2] = (float)x1;
	cb.rect[3] = (float)y1;
	cb.dim[0]  = (float)G.dim;
	cb.dim[1]  = (float)G.dim;
	cb.depth   = depth;
	DrawQuad(SHADER_RECT, 0, DepthIdx(true, 2, true), 0, 0, -1, &cb, NULL);
}

static void DoSprite(const GpuSprite* s)
{
	Cb cb;
	CopyBox box;
	bool need = s->need_dst || s->da;

	if (s->x1 <= s->x0 || s->y1 <= s->y0)
		return;
	memset(&cb, 0, sizeof(cb));
	cb.wm		 = s->wm;
	cb.hm		 = s->hm;
	cb.blendOn	 = s->blend_on;
	cb.blendK	 = s->blend_k;
	cb.needDst	 = need;
	cb.scale	 = s->scale;
	cb.dim[0]	 = (float)G.dim;
	cb.dim[1]	 = (float)G.dim;
	cb.rect[0]	 = (float)s->x0;
	cb.rect[1]	 = (float)s->y0;
	cb.rect[2]	 = (float)s->x1;
	cb.rect[3]	 = (float)s->y1;
	cb.org[0]	 = s->ox;
	cb.org[1]	 = s->oy;
	cb.k		 = s->scale;
	cb.uv[0]	 = s->u0;
	cb.uv[1]	 = s->v0;
	cb.size[0]	 = s->w;
	cb.size[1]	 = s->h;
	cb.textured	 = s->tex >= 0;
	cb.smooth	 = s->smooth;
	cb.tint		 = s->tint;
	cb.cw		 = s->cw;
	cb.t4444	 = s->t4444;
	cb.da		 = s->da;
	cb.flat		 = s->flat;
	cb.sz		 = s->sz;
	box.x0		 = s->x0;
	box.y0		 = s->y0;
	box.x1		 = s->x1;
	box.y1		 = s->y1;
	box.alphaToo = s->da != 0;
	DrawQuad(SHADER_SPRITE, 1, s->sdepth ? DepthIdx(true, s->zenable ? 1 : 2, true) : DepthIdx(false, 2, false),
			 s->slot, s->top, s->tex, &cb, need ? &box : NULL);
}

static void DrawInstances(const GpuTriState* st, const Cb* cb, const float* tris, int count, const CopyBox* copy)
{
	const size_t cbSize = AlignUp(sizeof(Cb), 16);
	const size_t bytes	= (size_t)count * GPUGE_TRI_FLOATS * sizeof(float);
	size_t off;
	VkDeviceSize voff;
	int depth = DepthIdx(st->ztest || st->zwrite, st->ztest ? 0 : 2, st->zwrite != 0);

	if (G.lost || !G.col[st->slot].image || !UploadAlloc(cbSize + bytes, &off))
		return;
	memcpy((uint8_t*)G.up.map + off, cb, sizeof(Cb));
	memcpy((uint8_t*)G.up.map + off + cbSize, tris, bytes);
	if (copy)
		CopyRegion(st->slot, copy);
	StartPass(st->slot);
	SetScissor(st->top);
	if (!GetPipeline(SHADER_TRI, 1, depth))
		return;
	BindDraw(SHADER_TRI, 1, depth, st->tex, off);
	voff = (VkDeviceSize)(off + cbSize);
	vk.CmdBindVertexBuffers(G.cmd, 0, 1, &G.up.buf, &voff);
	vk.CmdDraw(G.cmd, 4, (uint32_t)count, 0, 0);
}

static void DoTris(const GpuTriState* st, const float* tris, int count)
{
	Cb cb;
	int start = 0;

	if (count <= 0)
		return;
	memset(&cb, 0, sizeof(cb));
	cb.dim[0]	= (float)G.dim;
	cb.dim[1]	= (float)G.dim;
	cb.wm		= st->wm;
	cb.hm		= st->hm;
	cb.blendOn	= st->blend_on;
	cb.blendK	= st->blend_k;
	cb.needDst	= st->need_dst;
	cb.scale	= st->scale;
	cb.filter	= st->filter;
	cb.textured = st->tex >= 0;
	cb.litFog	= st->litfog;
	cb.fog		= st->fog;
	cb.fs		= st->fs;
	cb.fe		= st->fe;
	cb.fogCol	= st->fogcol;
	cb.a4444	= st->a4444;
	if (!st->need_dst)
	{
		DrawInstances(st, &cb, tris, count, NULL);
		return;
	}
	/* Blending reads what is already there: triangles that cannot touch each other go in one
	 * draw after one copy of their boxes, anything overlapping starts a new draw. */
	while (start < count)
	{
		int end = start, bx0 = 0x7FFFFFFF, by0 = 0x7FFFFFFF, bx1 = -1, by1 = -1;
		double sum = 0;
		CopyBox box;

		while (end < count && end - start < 64)
		{
			const float* b = tris + (size_t)end * GPUGE_TRI_FLOATS + 28;
			int x0 = (int)b[0], y0 = (int)b[1], x1 = (int)b[2], y1 = (int)b[3];
			bool hit = false;

			for (int j = start; j < end && !hit; j++)
			{
				const float* o = tris + (size_t)j * GPUGE_TRI_FLOATS + 28;

				hit = x0 < (int)o[2] && (int)o[0] < x1 && y0 < (int)o[3] && (int)o[1] < y1;
			}
			if (hit)
				break;
			{
				int nx0 = x0 < bx0 ? x0 : bx0, ny0 = y0 < by0 ? y0 : by0, nx1 = x1 > bx1 ? x1 : bx1,
					ny1	   = y1 > by1 ? y1 : by1;
				double own = (double)(x1 - x0) * (double)(y1 - y0);

				if (end > start && (double)(nx1 - nx0) * (double)(ny1 - ny0) > 4.0 * (sum + own) + 4096.0)
					break;
				bx0 = nx0;
				by0 = ny0;
				bx1 = nx1;
				by1 = ny1;
				sum += own;
			}
			end++;
		}
		if (end == start)
			end = start + 1;
		box.x0		 = bx0;
		box.y0		 = by0;
		box.x1		 = bx1;
		box.y1		 = by1;
		box.alphaToo = false;
		DrawInstances(st, &cb, tris + (size_t)start * GPUGE_TRI_FLOATS, end - start, &box);
		start = end;
	}
}

/* ---- uploads and read-back ----------------------------------------------------------------- */

static void DoTexture(int id, int w, int h, const uint8_t* rgba)
{
	VkBufferImageCopy rg;
	size_t off, bytes = (size_t)w * (size_t)h * 4;

	if (G.lost || id < 0 || id >= GPUGE_TEXTURES || w <= 0 || h <= 0)
		return;
	if (!G.tex[id].image || G.texW[id] != w || G.texH[id] != h)
	{
		/* what is recorded may still draw with the old image and descriptor */
		SubmitWait();
		FreeImage(&G.tex[id]);
		if (!NewImage(&G.tex[id], w, h, VK_FORMAT_R8G8B8A8_UINT,
					  VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT))
		{
			Log_Error("Gpu", "Vulkan: no memory for a %dx%d texture", w, h);
			if (G.dstCopy.view)
				WriteSet(id);
			return;
		}
		Transition(&G.tex[id], VK_IMAGE_ASPECT_COLOR_BIT);
		G.texW[id] = w;
		G.texH[id] = h;
		if (G.dstCopy.view)
			WriteSet(id);
	}
	if (!UploadAlloc(bytes, &off))
		return;
	memcpy((uint8_t*)G.up.map + off, rgba, bytes);
	EndPass();
	memset(&rg, 0, sizeof(rg));
	rg.bufferOffset				   = off;
	rg.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	rg.imageSubresource.layerCount = 1;
	rg.imageExtent.width		   = (uint32_t)w;
	rg.imageExtent.height		   = (uint32_t)h;
	rg.imageExtent.depth		   = 1;
	vk.CmdCopyBufferToImage(Rec(), G.up.buf, G.tex[id].image, VK_IMAGE_LAYOUT_GENERAL, 1, &rg);
	Barrier();
}

static void DoBackdrop(int x0, int y0, int w, int h, const uint16_t* px)
{
	VkBufferImageCopy rg;
	size_t off, bytes = (size_t)w * (size_t)h * 2;

	if (G.lost || w <= 0 || h <= 0 || x0 < 0 || y0 < 0 || x0 + w > 1024 || y0 + h > 1024)
		return;
	if (!UploadAlloc(bytes, &off))
		return;
	memcpy((uint8_t*)G.up.map + off, px, bytes);
	EndPass();
	memset(&rg, 0, sizeof(rg));
	rg.bufferOffset				   = off;
	rg.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	rg.imageSubresource.layerCount = 1;
	rg.imageOffset.x			   = x0;
	rg.imageOffset.y			   = y0;
	rg.imageExtent.width		   = (uint32_t)w;
	rg.imageExtent.height		   = (uint32_t)h;
	rg.imageExtent.depth		   = 1;
	vk.CmdCopyBufferToImage(Rec(), G.up.buf, G.back.image, VK_IMAGE_LAYOUT_GENERAL, 1, &rg);
	Barrier();
}

static void DoRead(int slot, uint16_t* dst, int row0, int row1, int col0, int col1)
{
	VkBufferImageCopy rg;
	VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
	size_t rowBytes;

	if (row0 < 0)
		row0 = 0;
	if (row1 > G.dim)
		row1 = G.dim;
	if (col0 < 0)
		col0 = 0;
	if (col1 > G.dim)
		col1 = G.dim;
	if (G.lost || row1 <= row0 || col1 <= col0 || !dst || !G.col[slot].image || !G.rb.map)
		return;
	rowBytes = (size_t)G.dim * 2;
	EndPass();
	memset(&rg, 0, sizeof(rg));
	rg.bufferOffset				   = (VkDeviceSize)row0 * rowBytes + (VkDeviceSize)col0 * 2;
	rg.bufferRowLength			   = (uint32_t)G.dim;
	rg.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	rg.imageSubresource.layerCount = 1;
	rg.imageOffset.x			   = col0;
	rg.imageOffset.y			   = row0;
	rg.imageExtent.width		   = (uint32_t)(col1 - col0);
	rg.imageExtent.height		   = (uint32_t)(row1 - row0);
	rg.imageExtent.depth		   = 1;
	vk.CmdCopyImageToBuffer(Rec(), G.col[slot].image, VK_IMAGE_LAYOUT_GENERAL, G.rb.buf, 1, &rg);
	mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
	vk.CmdPipelineBarrier(G.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0,
						  NULL);
	SubmitWait();
	if (G.lost)
		return;
	if (!G.rb.coherent)
	{
		VkMappedMemoryRange mr = {VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};

		mr.memory = G.rb.mem;
		mr.offset = 0;
		mr.size	  = VK_WHOLE_SIZE;
		vk.InvalidateMappedMemoryRanges(G.dev, 1, &mr);
	}
	for (int y = row0; y < row1; y++)
		memcpy(dst + (size_t)y * (size_t)G.dim + (size_t)col0,
			   (const uint8_t*)G.rb.map + (size_t)y * rowBytes + (size_t)col0 * 2, (size_t)(col1 - col0) * 2);
}

/* ---- device -------------------------------------------------------------------------------- */

static void Teardown(void)
{
	if (G.dev)
	{
		vk.DeviceWaitIdle(G.dev);
		FreeTargets();
		for (int i = 0; i < GPUGE_TEXTURES; i++)
			FreeImage(&G.tex[i]);
		FreeImage(&G.back);
		FreeImage(&G.dummy);
		FreeBuffer(&G.up);
		for (int s = 0; s < 3; s++)
		{
			for (int c = 0; c < 2; c++)
			{
				for (int d = 0; d < DEPTH_VARIANTS; d++)
				{
					if (G.pso[s][c][d])
						vk.DestroyPipeline(G.dev, G.pso[s][c][d], NULL);
				}
			}
		}
		if (G.dpool)
			vk.DestroyDescriptorPool(G.dev, G.dpool, NULL);
		if (G.layout)
			vk.DestroyPipelineLayout(G.dev, G.layout, NULL);
		if (G.setLayout)
			vk.DestroyDescriptorSetLayout(G.dev, G.setLayout, NULL);
		if (G.pass)
			vk.DestroyRenderPass(G.dev, G.pass, NULL);
		if (G.vsRect)
			vk.DestroyShaderModule(G.dev, G.vsRect, NULL);
		if (G.fsRect)
			vk.DestroyShaderModule(G.dev, G.fsRect, NULL);
		if (G.vsTri)
			vk.DestroyShaderModule(G.dev, G.vsTri, NULL);
		if (G.fsTri)
			vk.DestroyShaderModule(G.dev, G.fsTri, NULL);
		if (G.fsSprite)
			vk.DestroyShaderModule(G.dev, G.fsSprite, NULL);
		if (G.fence)
			vk.DestroyFence(G.dev, G.fence, NULL);
		if (G.pool)
			vk.DestroyCommandPool(G.dev, G.pool, NULL);
		vk.DestroyDevice(G.dev, NULL);
	}
	if (G.inst && vk.DestroyInstance)
		vk.DestroyInstance(G.inst, NULL);
	memset(&G, 0, sizeof(G));
}

static bool OpsInit(GpuGeApi api, int device)
{
	VkPhysicalDevice pds[VK_MAX_ADAPTERS];
	VkPhysicalDeviceProperties props;
	VkDeviceQueueCreateInfo qi	   = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
	VkDeviceCreateInfo di		   = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
	VkCommandPoolCreateInfo pi	   = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
	VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
	VkFenceCreateInfo fi		   = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
	const float prio			   = 1.0f;
	uint32_t n					   = VK_MAX_ADAPTERS;
	VkResult r;
	int family;

	(void)api;
	if (!LoadLoader() || !MakeInstance(&G.inst) || !LoadInstanceFns(G.inst))
		return false;
	r = vk.EnumeratePhysicalDevices(G.inst, &n, pds);
	if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || device < 0 || device >= (int)n)
		return false;
	G.pd   = pds[device];
	family = GraphicsFamily(G.pd);
	if (family < 0)
		return false;
	G.family = (uint32_t)family;
	vk.GetPhysicalDeviceProperties(G.pd, &props);
	vk.GetPhysicalDeviceMemoryProperties(G.pd, &G.mem);
	snprintf(G.device, sizeof(G.device), "%s", props.deviceName);

	qi.queueFamilyIndex		= G.family;
	qi.queueCount			= 1;
	qi.pQueuePriorities		= &prio;
	di.queueCreateInfoCount = 1;
	di.pQueueCreateInfos	= &qi;
	if (vk.CreateDevice(G.pd, &di, NULL, &G.dev) != VK_SUCCESS)
	{
		G.dev = VK_NULL_HANDLE;
		Log_Error("Gpu", "Vulkan could not start on %s", G.device);
		return false;
	}
	if (!LoadDeviceFns(G.dev))
	{
		/* Teardown must not call what was not found */
		vk.DestroyDevice = (PFN_vkDestroyDevice)vk.GetDeviceProcAddr(G.dev, "vkDestroyDevice");
		if (vk.DestroyDevice)
			vk.DestroyDevice(G.dev, NULL);
		G.dev = VK_NULL_HANDLE;
		Log_Error("Gpu", "Vulkan: %s lacks core functions", G.device);
		return false;
	}
	vk.GetDeviceQueue(G.dev, G.family, 0, &G.queue);
	G.maxDim = props.limits.maxImageDimension2D;
	if (props.limits.maxFramebufferWidth < G.maxDim)
		G.maxDim = props.limits.maxFramebufferWidth;
	if (props.limits.maxFramebufferHeight < G.maxDim)
		G.maxDim = props.limits.maxFramebufferHeight;
	G.align = 256;
	if (props.limits.minUniformBufferOffsetAlignment > G.align)
		G.align = (size_t)props.limits.minUniformBufferOffsetAlignment;
	if (props.limits.optimalBufferCopyOffsetAlignment > G.align)
		G.align = (size_t)props.limits.optimalBufferCopyOffsetAlignment;

	pi.flags			= VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
	pi.queueFamilyIndex = G.family;
	if (vk.CreateCommandPool(G.dev, &pi, NULL, &G.pool) != VK_SUCCESS)
		return false;
	ai.commandPool		  = G.pool;
	ai.level			  = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	ai.commandBufferCount = 1;
	if (vk.AllocateCommandBuffers(G.dev, &ai, &G.cmd) != VK_SUCCESS ||
		vk.CreateFence(G.dev, &fi, NULL, &G.fence) != VK_SUCCESS)
		return false;
	if (!MakeShaders() || !MakeRenderPass() || !MakeLayouts())
	{
		Log_Error("Gpu", "Vulkan: shaders or layouts could not be made on %s", G.device);
		return false;
	}
	if (!NewBuffer(&G.up, UPLOAD_SIZE,
				   VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
					   VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
				   0) ||
		!NewImage(&G.back, 1024, 1024, VK_FORMAT_R16_UINT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
				  VK_IMAGE_ASPECT_COLOR_BIT) ||
		!NewImage(&G.dummy, 1, 1, VK_FORMAT_R8G8B8A8_UINT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
				  VK_IMAGE_ASPECT_COLOR_BIT))
	{
		Log_Error("Gpu", "Vulkan: no memory to start on %s", G.device);
		return false;
	}
	Transition(&G.back, VK_IMAGE_ASPECT_COLOR_BIT);
	Transition(&G.dummy, VK_IMAGE_ASPECT_COLOR_BIT);
	ClearColor(&G.back, 0);
	ClearColor(&G.dummy, 0);
	SubmitWait();
	return !G.lost;
}

static void OpsShutdown(void)
{
	Teardown();
}

static bool OpsScale(int scale)
{
	return MakeTargets(scale);
}

static void OpsClearSlot(int slot)
{
	ClearSlotVk(slot);
}

static void OpsClearPlanes(void)
{
	ClearPlanesVk();
}

static void OpsFlush(void)
{
	SubmitWait();
}

static const GpuCmdOps k_ops = {OpsInit, OpsShutdown, OpsScale, OpsClearSlot, OpsClearPlanes, DoTexture, DoBackdrop,
								DoFill,	 DoDepthFill, DoSprite, DoTris,		  DoRead,		  OpsFlush};

/* ---- public ---------------------------------------------------------------------------------- */

static int s_found = -1;
static char s_names[VK_MAX_ADAPTERS][256];
static int s_index[VK_MAX_ADAPTERS]; /* position in vkEnumeratePhysicalDevices */

/* Cards that can run it, looked for once with a throw-away instance. */
static int ScanAdapters(void)
{
	VkInstance inst = VK_NULL_HANDLE;
	VkPhysicalDevice pds[VK_MAX_ADAPTERS];
	uint32_t n = VK_MAX_ADAPTERS;
	int count  = 0;
	VkResult r;

	if (s_found >= 0)
		return s_found;
	if (!LoadLoader() || !MakeInstance(&inst))
		return s_found = 0;
	if (!LoadInstanceFns(inst))
	{
		if (vk.DestroyInstance)
			vk.DestroyInstance(inst, NULL);
		return s_found = 0;
	}
	r = vk.EnumeratePhysicalDevices(inst, &n, pds);
	if (r == VK_SUCCESS || r == VK_INCOMPLETE)
	{
		for (uint32_t i = 0; i < n; i++)
		{
			VkPhysicalDeviceProperties props;

			if (!Suitable(pds[i]))
				continue;
			vk.GetPhysicalDeviceProperties(pds[i], &props);
			snprintf(s_names[count], sizeof(s_names[0]), "%s", props.deviceName);
			s_index[count++] = (int)i;
		}
	}
	vk.DestroyInstance(inst, NULL);
	return s_found = count;
}

static int Vk_ListAdapters(GpuGeApi api, char* out, size_t size)
{
	size_t used = 0;
	int n;

	if (out && size)
		out[0] = 0;
	if (api != GPUGE_API_VULKAN)
		return 0;
	n = ScanAdapters();
	for (int i = 0; i < n && out && size; i++)
	{
		int w = snprintf(out + used, used < size ? size - used : 0, "%s\n", s_names[i]);

		if (w > 0 && used + (size_t)w < size)
			used += (size_t)w;
	}
	return n;
}

static bool Vk_Open(GpuGeApi api, const char* adapter)
{
	char list[4096];
	int count, index;

	if (api != GPUGE_API_VULKAN)
		return false;
	GpuCmd_Close();
	count = Vk_ListAdapters(api, list, sizeof(list));
	if (count < 1)
		return false;
	index = GpuCmd_FindAdapter(list, count, adapter);
	if (index < 0)
		index = 0;
	if (!GpuCmd_Start(&k_ops, api, s_index[index]))
		return false;
	Log_Info("Gpu", "Vulkan renderer on %s", G.device);
	return true;
}

static const char* Vk_DeviceName(void)
{
	return GpuCmd_IsOpen() ? G.device : "";
}

static const GpuGeBackend k_backend = {Vk_ListAdapters, Vk_Open,		 GpuCmd_Close,	   GpuCmd_IsOpen,
									   Vk_DeviceName,	GpuCmd_SetScale, GpuCmd_ClearSlot, GpuCmd_ClearPlanes,
									   GpuCmd_Texture,	GpuCmd_Backdrop, GpuCmd_Fill,	   GpuCmd_DepthFill,
									   GpuCmd_Sprite,	GpuCmd_Tris,	 GpuCmd_Sync,	   GpuCmd_Read,
									   GpuCmd_Flush};

const GpuGeBackend* GpuVk_Backend(void)
{
	return &k_backend;
}

#endif
