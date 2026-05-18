================================================================
  Exercise Rep Counter with Voice
  README
================================================================

OVERVIEW
--------
A Windows desktop application that counts from 1 to 60 with a
male voice narration. Designed for timed exercise sets
(1 count per second = 60-second set).

Features:
  - Dark-themed GUI with large number display
  - Green START / Red STOP buttons
  - Progress bar showing completion
  - Male text-to-speech voice (Microsoft SAPI 5)
  - Auto-stops at 60 and re-enables START for the next set


REQUIREMENTS
------------
  - Windows 10 or later
  - Visual Studio 2019/2022 (Community edition is free)
    OR Visual Studio Build Tools with C++ workload
  - Windows SDK (installed with Visual Studio)


HOW TO BUILD
------------
1. Open "Developer Command Prompt for Visual Studio"
   (Start Menu > Visual Studio > Developer Command Prompt)

2. Navigate to the project folder:
      cd C:\ExerciseCounter

3. Run the build script:
      build.bat

4. If successful, run:
      ExerciseCounter.exe

   Or simply double-click ExerciseCounter.exe in File Explorer.


MANUAL BUILD COMMAND
--------------------
From a Developer Command Prompt:

  cl /EHsc /O2 /W3 /DUNICODE /D_UNICODE main.cpp /Fe:ExerciseCounter.exe /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib ole32.lib


HOW TO USE
----------
1. Launch ExerciseCounter.exe
2. Click START to begin the 60-count exercise timer
3. The app counts 1..60, speaking each number aloud
4. A progress bar shows how far along you are
5. Click STOP at any time to pause early
6. After reaching 60, press START again for another set


VOICE NOTES
-----------
The app uses Microsoft SAPI 5 for text-to-speech and
automatically selects a male voice (e.g. Microsoft David).

If no male voice is installed, it falls back to the default
system voice. You can install additional voices via:
  Settings > Time & Language > Speech > Manage voices


CREATING AN INSTALLER / SETUP
------------------------------
The compiled ExerciseCounter.exe is a standalone portable
executable — no installer is strictly needed.

If you want a proper setup wizard (.msi or setup.exe):
  - Inno Setup (free): https://jrsoftware.org/isinfo.php
  - NSIS (free): https://nsis.sourceforge.io/
  - WiX Toolset (free): https://wixtoolset.org/

Simply point the installer tool at ExerciseCounter.exe.
