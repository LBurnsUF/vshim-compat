# vsim_wrap: Questa/ModelSim Compatibility Shim

## Overview

**vsim_wrap** is a small utility designed to fix a persistent compatibility issue between Intel/Altera Quartus and modern versions of the Questa simulation engine.

In older Quartus projects, the software hardcodes a command-line flag called `-novopt` (No Optimization). **Modern Questa (2021+) will crash** if it encounters this flag. This shim intercepts the call, removes the flag, and redirects the request to the correct simulator.

---

## Why This is Necessary

When you click "Run Simulation" in Quartus, the software does two things that this shim fixes:

1. **Command Line Error:** It calls `vsim.exe -novopt ...`, which causes an immediate crash in newer Questa versions.
2. **Hardcoded Scripts:** It generates `.do` scripts that *also* contain the `-novopt` command internally. Even if you manually fix the command line, the script inside will still fail.

---

## Features

* Automatically removes `-novopt` from both the command line and generated `.do` files.
* Scans your system's `PATH` to find the newest version of the simulator available.
* Patches scripts in memory so you don't have to manually edit Quartus-generated files.
* Correctly sets up folder paths so the real simulator can find its required libraries.

---

## Installation & Setup

### 1. Preparation

1. Compile the source code into `vsim.exe` (or download the release).
2. Create a folder for the shim (e.g., `C:\QuestaShim\`).
3. Place the compiled `vsim.exe` in that folder.

### 2. Update Your Path

1. Open the **Start Menu**, type "Edit the system environment variables," and hit Enter.
2. Click **Environment Variables**, find **Path** under "User variables," and click **Edit**.
3. Add your shim directory to Paths, preferably at the top. This will ensure the shim is found first.
4. Ensure that there is at least one path present to a ModelSim/Questa. This should be automatically added when installing a simulator.

### 3. Configure Quartus

1. Open **Quartus Prime**.
2. Go to **Tools** -> **Options** -> **EDA Tool Options**.
3. In the **Questa Intel FPGA** field, browse to your shim directory and select it.

---

## Technical Details

### The Tcl procedure
> **Note:** In Tcl scripting, a `proc` is a **Procedure** (similar to a function in C++).

The shim creates a custom procedure named `vsim` inside the simulator's memory. When a script calls `vsim -novopt`, our custom function catches it, deletes the `-novopt` text, and passes the remaining instructions to the real engine.

### Version Scoring Heuristics

The shim uses a scoring system to ensure students are using the newest tool available:

| Feature | Score Adjustment | Reason |
| --- | --- | --- |
| **"questa"** | +1000 | Prefer modern Questa over old ModelSim. |
| **"win64"** | +250 | Prefer 64-bit performance. |
| **"win32"** | -250 | Penalize older 32-bit architecture. |

---

## Troubleshooting

If simulations are not launching, check the **vsim_wrap.log** file inside your shim folder. It contains:

* Every version of `vsim.exe` found on your computer.
* The score assigned to each version.
* The final command line used to launch the simulation.