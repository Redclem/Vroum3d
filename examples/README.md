# PBR / glTF Examples

## `pbr_scene`
Loads a static glTF/GLB scene, bakes static shadow maps, and renders it with GPU cluster culling and Hi-Z occlusion culling.

- **Usage:** `./pbr_scene [path/to/model.gltf]` (defaults to `models/scene.gltf`)
- **Controls:**
  - `W` / `A` / `S` / `D`: Move camera
  - Left or Right mouse button + drag: Look around

## `pbr_animation`
Loads an animated and/or morphed glTF/GLB model, plays skeletal and morph target animations via `AnimationPlayer`, and renders with per-frame dynamic shadow maps.

- **Usage:** `./pbr_animation [path/to/model.gltf]` (defaults to `models/animated.gltf`)
- **Controls:**
  - `C`: Toggle between **Orbit / Third-Person** camera (default) and **FPS** camera
  - `W` / `A` / `S` / `D`: Move orbit target (in Orbit mode) or camera (in FPS mode)
  - Left or Right mouse button + drag: Orbit around target / Look around
  - Mouse wheel: Zoom in/out (in Orbit mode)
  - `Space`: Pause / resume animation playback
  - `1`–`9`: Switch between animation clips (if the asset has multiple)
