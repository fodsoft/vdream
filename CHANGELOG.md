### [MEGA UPDATE]

<p align="center">
  <img width="200" src="https://github.com/user-attachments/assets/2c4c7038-a080-41ae-9cbf-f30a64fa08ab" />
  <img width="200" src="https://github.com/user-attachments/assets/61a9d771-c9aa-4311-974f-ad28d647dbc8" />
  <img width="200" src="https://github.com/user-attachments/assets/4b3757eb-f85a-4950-8795-460aef870243" />
  <img width="200" src="https://github.com/user-attachments/assets/be2cf010-a24d-4d15-98d6-5efbefd72622" />
</p>

**Fixes and additions:**
- Compatibility has been expanded to include V.Smile, V.Smile Baby, and V.Flash (V.Smile Pro)

- Migrated the WPF (C#/XAML) gui to Qt6 (C++).

- A dark theme has been added.

- An in-game menu has been added.

- It has been ported to Linux and Android.

- A debugger has been added with several useful features, such as viewing registers and their values, viewing the emulated console's memory, setting breakpoints, viewing loaded sprites and tiles and exporting them, viewing loaded 3D models and exporting them, and a feature designed for cheating in games that allows you to search for and change values, similar to what Cheat Engine does.

- A free-camera tool has been added to allow for free movement (Works for all three systems).

- Added a disc filesystem viewer to browse V.Flash game file structures and extract resources.

- Two test ROMs have been added—one for V.Smile and V.Smile Baby, and another for V.Flash (V.Smile Pro)—to test various features without needing the BIOS, downloading homebrew, or using commercial games.

- Some BIOS files—such as V.Flash or V.Smile Motion—can now be booted without a game, just like turning on the console with no cartridge inserted. (Currently, only V.Flash has a dedicated menu option to do this easily, though it works with all supported BIOS files by loading the BIOS .bin as a game via System > Open ROM).

- Support for achievements has been added via RetroAchievements (the platform does not yet have achievements for any of the three systems).

- Per-game settings have been added.

- Several useful configuration options have been added.

- Changed the project license from proprietary (gui) and MIT (core) to GPLv3 for the entire project, so the project is now completely open-source.

- The core has been completely rewritten; it is no longer based on V.Frown and has been renamed from vdream_core to vdcore.


**Known issues and removals:**
- Performance in most V.Flash (V.Smile Pro) games is still in very early stages, as the emulation core for V.Flash is inspired by recent projects and discoveries by WizzardSK, Sean Hoyt (deadman96385) and other users.

- The project is still unfinished; several provisional components were AI-assisted and are pending a complete rewrite from scratch.

- The debugger's 3D viewer sometimes displays models that are misoriented and textures that are mapped incorrectly.

- Many of the translations have been removed due to the significant expansion of the gui to include only English, Spanish, and French. In the future, the translations will be migrated to Crowdin so they can be expanded and improved more easily.
