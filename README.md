# DirectX 11 Table Viewer + 3D RGB Visualizer + Asynchronous GPU Sorter

A high-performance C++ DirectX 11 desktop GUI application featuring a 2D scrollable table viewer, **2D & 3D RGB colored surface graph visualizer**, **1,000,000 (1 Million) Rows GPU stress test engine**, **Asynchronous GPU & Parallel Tiled Sorter with Modal Progress Overlay**, minimalist pitch-black terminal theme, crisp antialiased typography, and a **real-time TCP Socket Database Engine** with password authentication.

---

## Key Features

1. **Asynchronous GPU & Parallel Tiled Sorter**:
   - **Zero UI Thread Lock**: Background worker pipeline prevents OS "Not Responding" alerts on low-end hardware.
   - **Tiled Multi-Threaded Engine**:
     - *Stage 1: Parallel Key Extraction* (Contiguous memory buffering).
     - *Stage 2: Tiled Multi-Threaded Sort* (Hardware concurrency tiles).
     - *Stage 3: Parallel N-Way Merge & Index Buffer Assembly*.
   - **Modal Progress Overlay ($> 50,000$ Rows)**:
     - Automatically blocks background clicks to eliminate race conditions.
     - Live percentage progress bar with matrix green accents.
     - Telemetry HUD: Target column, row count, current stage, elapsed time, and sorting speed ($M/s$).
     - **`[ ❌ CANCEL SORT ]`** button for instant ($< 1$ms) cancellation of accidental clicks.
   - **Instant In-Place Sort ($\le 50,000$ Rows)**: Smaller datasets sort instantaneously in-place without modal interruption.

2. **1,000,000 (1 Million) Rows GPU Stress Test Engine**:
   - **16,000,000 In-Memory Data Cells**: Bulk pre-allocated generation in $< 0.35$ seconds.
   - **60+ FPS Virtualized 2D Scrolling**: Hardware-clipped scrolling across 1,000,000 rows without dropped frames.
   - **Instant Jump-to-Row**: Navigate immediately to any target row index (e.g. jump to row `750,000`).
   - **3D Graph Aggregation**: Smooth 3D RGB surface rendering across the 1,000,000 data points.

3. **2D & 3D RGB Colored Graph Visualizer**:
   - **3-Column Numeric Selection**: Choose X-Axis, Y-Axis/Depth, and Z-Axis/Altitude.
   - **3D Coordinate Axes**: Red X, Green Y (Altitude), Blue Z (Depth) with directional labels.
   - **Rotating 3D Orbit Camera**: Drag to orbit, mouse wheel to zoom, toggleable **Auto-Spin**.
   - **Modes & Palettes**: 3D RGB Surface, 3D Point Cloud with drop-lines, 3D Wireframe, and 2D Scatter across 5 colormaps (*Turbo RGB*, *Jet*, *Plasma*, *Matrix Neon*, *Fire Amber*).

4. **Real-Time Database Engine (`bin\db_server.exe`)**:
   - 1,500-row in-memory stream with rapid price & metric mutations at 10–60 Hz.
   - Password-authenticated TCP socket server (`AUTH admin123`).

---

## Keyboard & Mouse Shortcuts

| Action | Control |
|---|---|
| **Sort Column (Async/Parallel)** | Click any column header |
| **Cancel Active Sort** | Click **"[ ❌ CANCEL SORT ]"** in the progress modal |
| **1M Stress Test** | Click **"[ ⚡ 1M ROWS GPU STRESS TEST ]"** in left repository |
| **Toggle 3D Graph / Table** | `Ctrl + G` or click **"[ 📊 3D GRAPH ]"** / **"[ 📋 TABLE ]"** |
| **Rotate 3D Camera** | Click & drag inside the 3D graph viewport |
| **Zoom 3D Camera** | Mouse Wheel inside the 3D graph viewport |
| **Reset 3D Camera** | Click **"[ RESET CAMERA ]"** |
| **Connect to Socket DB** | `Ctrl + K` or click **"[ CONNECT SOCKET DB ]"** |
| **Spawn Local Server** | `Ctrl + S` or click **"[ SPAWN LOCAL DB ENGINE ]"** inside modal |
| **Vertical Scroll** | Mouse Wheel / Drag Vertical Scrollbar |
| **Horizontal Scroll** | `Shift + Mouse Wheel` / Drag Horizontal Scrollbar |
| **Export to CSV** | `Ctrl + E` or click **"[ DUMP CSV ]"** |

---

## How to Build and Run

```cmd
build.bat
run.bat
```
