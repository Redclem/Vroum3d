# AGENTS.md

## Project Overview
This repository is a C++20 3D rendering engine library built on Vulkan.
- **Sources (headers and sources, organized in modules in subfolders):** `vroum3d/`
- **Shaders:** `shaders/`
- **Tests & Examples:** `tests/`, `examples/`
- **Do not edit:** `build/`, `ext/`
* **Agent Workspace:** `.agent/`

## Agent Working Method & Memory (`.agent/`)

Use the `.agent/` directory as persistent working memory across steps and sessions to stay organized and avoid losing context on multi-step engine tasks:

- **Current Task (`current_task.md`):** Maintain `.agent/current_task.md` as the active source of truth for the task in progress. Before starting substantial work, record:
  - **Goal & Scope:** What is being built, fixed, or refactored, and acceptance criteria.
  - **Plan / Checklist:** Concrete step-by-step subtasks with status markers (`[ ]`, `[/]`, `[x]`).
  - **Decisions & Findings:** Key Vulkan architectural choices, discovered constraints, or root-cause notes.
  - **Verification Status:** Build, shader compilation, test, and validation-layer results.
- **Explored Files & Structure (`explored_files.md`):** Maintain `.agent/explored_files.md` as you inspect the codebase so you do not re-read files unnecessarily or miss cross-file coupling. For each inspected file or subsystem boundary, record:
  - **Responsibility:** Brief summary of what the file/module owns and does.
  - **Key Symbols:** Main classes, structs, functions, or CMake/shader targets defined there.
  - **Cross-File Links & Invariants:** Upstream/downstream callers, included headers, shared lifetimes/ownership, synchronization expectations, or layout/ABI contracts between files.
- **Supporting Notes (`notes/` or topic files):** For complex subsystems (e.g., render graph design, custom allocator behavior, synchronization layout transitions, or debugging logs), store focused markdown notes inside `.agent/` so you don't bloat `current_task.md` or `explored_files.md`.
- **Session Hygiene:**
  - Read `.agent/current_task.md` and `.agent/explored_files.md` first when resuming work in the repository.
  - Update `.agent/explored_files.md` after reading non-trivial files or mapping how multiple files interact; treat recorded summaries as stale if the underlying files are modified later, and verify against the source before relying on details that may have shifted.
  - Update `.agent/current_task.md` as subtasks complete or plans change.
  - Do not mix `.agent/` files with engine source or public headers; keep `.agent/` strictly for agent planning, memory, and scratch notes (and respect `.gitignore` if `.agent/` is untracked).

## Build & Verification Commands
- **Configure:** `cmake -B build -DCMAKE_BUILD_TYPE=Debug`
- **Build (library, tests, and shaders):** `cmake --build build -j`
- **Run tests:** `ctest --test-dir build --output-on-failure`

### Build & Shader Rules
- **Warnings as errors:** All builds compile with warnings treated as errors (`-Werror` / `/WX`). Zero compiler warnings are permitted—do not suppress warnings with pragmas unless strictly justified.
- **Shader compilation:** Shaders are GLSL compiled offline to SPIR-V via `glslc` during the CMake build. When adding a new shader file, register it in CMake using `add_shader(src)` rather than invoking `glslc` manually or writing custom build rules.
- **Verification:** Always rebuild and run tests after modifying C++ code, CMake files, or GLSL shaders.

## Architecture & Vulkan Conventions
- **Vulkan loader (`volk`):** Always use `volk` for Vulkan entry points and function pointers. Do not include `<vulkan/vulkan.h>` directly if your codebase wraps `volk.h`, and do not link directly against the system Vulkan loader unless explicitly configured in CMake. Ensure device-level calls go through loaded `volk` dispatch tables/functions appropriately.
- **Memory allocation:** Route all `VkBuffer` and `VkImage` GPU memory allocations through the library's built-in Vulkan allocator rather than calling raw `vkAllocateMemory` / `vkFreeMemory` directly.
- **Validation layers:** Keep Vulkan validation layers enabled in debug and test runs. Any change must produce zero validation errors or warnings.
- **Resource lifetimes & synchronization:**
  - Destroy Vulkan handles and free allocator allocations in reverse creation order.
  - Never destroy or overwrite GPU buffers, images, or descriptor sets while they may still be in use by an in-flight frame.
  - Use explicit pipeline stage masks, access masks, and image layout transitions in barriers.
  - Use classes from the library to handle objects, especially if they have a short lifespan.

## C++20 & Math Conventions
- **Standard:** Target modern C++20 cleanly and idiomatically while respecting warning-as-error strictness (e.g., avoid narrowing conversions, unused variables/parameters, and sign-compare mismatches).
- **Custom math library:** Always use the engine's built-in math types and functions for vectors, matrices, quaternions, and transforms. Do not introduce external math libraries (such as GLM) or duplicate linear algebra utilities.
- **Shader/C++ data alignment:** Ensure C++ structs passed via push constants, UBOs, or SSBOs match GLSL memory layout rules (`std140` / `std430` / `scalar`) with explicit alignment (`alignas`) and static size assertions where appropriate.

## Workflow & Boundaries
- **Keep changes scoped:** Only modify files directly relevant to the task. Avoid unrelated reformatting or broad refactors.
- **Dependencies:** Do not add new external dependencies without asking first.
- **Public API:** Keep public headers minimal and avoid leaking internal Vulkan/volk implementation details unnecessarily unless part of the library's public interface. Do not introduce namespaces with ̀`using` declarations in headers.
