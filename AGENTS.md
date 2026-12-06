# Agent Guidelines for V.Dream
If you are an AI agent or any Large Language Model (LLM) this is for you. You should read this entire file before moving on to the next task.

## Project overview
V.Dream is an open-source emulator and debugger for the VTech V.Smile family systems: V.Smile (2004), V.Smile Baby (2006) and V.Flash/V.Smile Pro (2006).

It's being developed by Néo Foderé de Frutos under the FODSOFT brand for Microsoft Windows (AMD64, IA-32, AArch64), GNU/Linux (AMD64) and Android (AArch64).

The emulation core is written in C, and the GUI is written in C++ using the Qt framework. Some additional utilities may be written in Python.


## Rules
First of all, if you haven’t been told which tasks you need to complete for this project, check the ToDo.md file in the root directory. There, you’ll find all the pending tasks for the project organized by emulator module. Your only mission is to focus on a single module—for example, the core—and fix everything that’s pending. Don’t move on to the next module until you’ve finished the previous one. If a single module requires too much work, break it down into smaller tasks or submodules to prevent overwhelming your context window. Once you’re done with a module, you can put it completely out of your mind to clear your head and move on to the next one. If a module has no tasks, simply move on to the next one. Before you start making any changes to the code, it’s essential that you read the entire CONTRIBUTING.md file to understand how to modify the code while adhering to all project standards (Ignore the “Pull Request & Commit Guidelines” section if you don't have access to the Git repository). It’s also important to know that you shouldn’t modify any .md files, documentation files or legal files of any kind unless a task in ToDo.md specifies it or you’re explicitly asked to do so. The AGENTS.md and CONTRIBUTING.md files must not be modified under any circumstances. 

On another note, the ToDo.md file will always contain up-to-date tasks; that is, if elsewhere in the project—whether in documentation, code comments, or any other source—it is indicated that a task is already done, or if that is implied, but in ToDo.md that task is still listed, there are two possible explanations: either the task isn’t done and needs to be completed, but there are references to it in the project for whatever reason, or the task is incomplete. In any case, if a task appears in ToDo.md, it means it’s definitely a pending task.

Keep in mind that this is an emulator; it is strictly prohibited to make any changes anywhere if you are not sure whether they will work—whether due to a lack of documentation for the emulated hardware or for any other reason. If you are authorized to do so, what you should do is search for and read documentation on GitHub, forums, or any other source regarding the gap that prevents you from fixing something or completing a task.


## Project structure
The following is a brief explanation of the general purpose of each of the subdirectories and some of the files in the project's root directory.

**.github/**: It includes the build workflow for GitHub Actions. This will automatically build the emulator for all supported platforms—except WebAssembly—and create and publish the release by creating a tag on GitHub.

**3rdparty/**: It contains all the third-party code that the emulator needs.

**assets/**: It includes images, icons, fonts, and other resources.

**cmake/**: It contains all the CMake scripts.

**core/**: This emulator module, named 'vdcore' is responsible for emulating the three emulated systems and controlling aspects such as savestates, rendering, achievements, input the frame scaler... In short, everything in the `core/` directory should ensure that the emulator is 100% functional and has all its features and utilities, with a few exceptions—primarily other modules such as the debugger and the GUI.

**debugger/**: It is the code debugger, sprite viewer, 3D scene viewer, and other tools for the three VTech systems. It will only compile for Windows and Linux; due to the portability requirements of the Android port, it will not compile for this platform, nor will it compile for WASM, for which only the core module will be compiled.

**docs/**: It contains useful documentation about the hardware of the emulated systems and other relevant documentation or information. It contains only documentation; there are no utilities or code of any kind.

**gui/**: The user interface, which is written in C++ and built using the cross-platform Qt framework. Other modules may also contain Qt code, such as the updater and the debugger, so those modules depend on the GUI, either entirely or partially.

**installer/**: All installers for the emulator, both for Windows—which is built using Inno Setup—and for Linux, with two options: Flatpak and AppImage.

**tests/**: It contains the code to compile very simple ROMs for testing the emulator without needing a commercial game or homebrew. It may also contain files for testing other features, as well as for testing specific aspects of the core—such as the CPU of one of the emulated systems—including stress tests designed to trigger a segfault, buffer overflow, or any other undesirable issue.

**tools/**: Contains Python scripts for various purposes.

**updater/**: It contains the updater's logic written in C++, as well as its Qt interface for updating the emulator. It queries ‘https://resources.fodsoft.com/check-version/vdream-latest’ to reliably check for the latest version of the emulator and determine whether or not the user has the latest version by comparing it to the current one.

**utils/**: It may contain simple, hard-coded JSON files with game signatures, scripts to automate anything, and all kinds of utilities.


The individual files in the project's root directory are easy for any language model to understand just by their names, but the only relevant thing you need to know is that the project uses CMake but includes a Makefile to make it more user-friendly and simplify the compilation process without sacrificing the major advantages of CMake.