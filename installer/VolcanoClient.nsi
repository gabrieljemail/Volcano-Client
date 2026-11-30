; Volcano Client — stable alpha installer (NSIS)
;
; Build (Release first, then the installer):
;   powershell .\release.ps1                          # -> build-release\VolcanoClient.exe
;   makensis /DVERSION=0.7.4 installer\VolcanoClient.nsi
; Output: installer\Volcano-Client-Install-Win64.exe
;
; Requires NSIS 3.x (the standard installer bundles the MUI2 plugin set).

!ifndef VERSION
  !define VERSION "0.0.0"
!endif

!define APP_NAME        "Volcano Client"
!define APP_EXE         "VolcanoClient.exe"
!define PUBLISHER       "Volcano"
!define INSTALL_SUBDIR  "Programs\Volcano Client"
!define UNINSTALL_KEY   "Software\Microsoft\Windows\CurrentVersion\Uninstall\VolcanoClient"

; Repo root relative to this script (installer\VolcanoClient.nsi -> repo root),
; and the Release build directory release.ps1 produces.
!define ROOT     "..\\"
; CI passes its own build folder (/DDIST_DIR=<folder>\, with the trailing backslash).
!ifndef DIST_DIR
  !define DIST_DIR "${ROOT}build-release\\"
!endif

; Ships ${DIST_DIR}<file> when the build produced it (the Visual C++ runtime DLLs are copied there only when found).
!macro ShipIfPresent FILE
  !if /FileExists "${DIST_DIR}${FILE}"
    File "${DIST_DIR}${FILE}"
  !endif
!macroend

Name "${APP_NAME} ${VERSION}"
OutFile "Volcano-Client-Install-Win64.exe"
Unicode true

; Per-user install: no admin rights needed, lands in %LOCALAPPDATA%.
RequestExecutionLevel user
InstallDir "$LOCALAPPDATA\${INSTALL_SUBDIR}"
InstallDirRegKey HKCU "${UNINSTALL_KEY}" "InstallLocation"

; LZMA is the same compression algorithm 7-Zip uses; NSIS can't embed a
; literal .7z archive, but /SOLID lzma gets equivalent ratios.
SetCompressor /SOLID lzma

; --- GUI pages ---------------------------------------------------------------

!include "MUI2.nsh"

!define MUI_ABORTWARNING
; TODO: drop an app.ico into resources\icons\ and uncomment for a branded
; installer/window icon. Left undefined, NSIS uses its default.
; !define MUI_ICON "${ROOT}resources\icons\app.ico"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_FINISH

!insertmacro MUI_LANGUAGE "English"

; --- Install -----------------------------------------------------------------

Section "Volcano Client" SecMain
  SetOutPath "$INSTDIR"

  ; Core executable + OpenSSL runtime DLLs from the Release build
  ; (release.ps1 -> build-release\). The DLLs are import libs for the MD
  ; build — see CMakeLists.txt; the actual code lives in these DLLs.
  File "${DIST_DIR}${APP_EXE}"
  File "${DIST_DIR}libcrypto-4-x64.dll"
  File "${DIST_DIR}libssl-4-x64.dll"
  ; OpenAL Soft (loaded by name before the old OpenAL in System32) and its license.
  File "${DIST_DIR}OpenAL32.dll"
  File "${DIST_DIR}OpenAL-Soft-LICENSE.txt"
  ; The Visual C++ runtime, so a PC without the redistributable can start the client (see CMakeLists.txt).
  !insertmacro ShipIfPresent "vcruntime140.dll"
  !insertmacro ShipIfPresent "vcruntime140_1.dll"
  !insertmacro ShipIfPresent "msvcp140.dll"
  !insertmacro ShipIfPresent "msvcp140_atomic_wait.dll"

  ; Root-level resources the code loads by relative path.
  SetOutPath "$INSTDIR\resources"
  File "${ROOT}resources\crosshair.png"
  File "${ROOT}resources\crosshair-entity.png"
  File "${ROOT}resources\splash-screen.png"
  File "${ROOT}resources\logo.png"          ; window + menu-screen logo
  File "${ROOT}resources\logo_large.png"    ; main menu layout logo
  File "${ROOT}resources\cursor.png"        ; the menu mouse cursor
  File "${ROOT}resources\commands.json"     ; chat command descriptions

  ; Pincel XML screen layouts (layouts\*.xml), loaded at runtime by relative path. The generated *Layout.hpp
  ; headers next to them are build-time only.
  SetOutPath "$INSTDIR\layouts"
  File /r /x "*.hpp" "${ROOT}layouts\*.*"

  ; Volcano's own shaders (compiled .spv plus GLSL sources).
  SetOutPath "$INSTDIR\resources\shaders"
  File /r "${ROOT}resources\shaders\*.*"

  ; The example shader pack (Volcano's own overlay shaders).
  SetOutPath "$INSTDIR\resources\shaderpacks"
  File /r "${ROOT}resources\shaderpacks\*.*"

  ; minecraft-data (PrismarineJS, MIT) — required at startup by
  ; BlockRegistry/EntityRegistry/ItemRegistry. This is data, not Mojang's
  ; copyrighted asset files; Mojang assets themselves are NOT shipped.
  ; Shipped only when the build machine has it (a CI checkout doesn't: it is not in git). Without it the client
  ; downloads it from GitHub on first run, after asking (BaseAssets).
  !if /FileExists "${ROOT}resources\minecraft-data\data\pc\26.1\blocks.json"
    SetOutPath "$INSTDIR\resources\minecraft-data"
    File /r "${ROOT}resources\minecraft-data\*.*"
  !endif

  ; Volcano's own entity models (chest.json etc.) — EntityRenderer::Init
  ; reads these unconditionally.
  SetOutPath "$INSTDIR\resources\volcano"
  File /r "${ROOT}resources\volcano\*.*"

  ; Fonts. Minecraft.ttf is "Minecraft Seven", a fan-made replica — not
  ; Mojang's font — so it ships. DroidSans is bundled as a fallback.
  SetOutPath "$INSTDIR\resources\fonts"
  File "${ROOT}resources\fonts\Minecraft.ttf"
  File "${ROOT}resources\fonts\DroidSans.ttf"
  ; The menu font (the screens drawn by Pincel).
  File "${ROOT}resources\fonts\Inter.ttc"

  ; Runtime data directories the client expects next to the exe.
  CreateDirectory "$INSTDIR\mods"
  CreateDirectory "$INSTDIR\saves"
  CreateDirectory "$INSTDIR\logs"
  CreateDirectory "$INSTDIR\screenshots"

  ; Start-menu shortcut + uninstaller registration.
  CreateDirectory "$SMPROGRAMS\${APP_NAME}"
  CreateShortcut "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}"
  CreateShortcut "$SMPROGRAMS\${APP_NAME}\Uninstall.lnk" "$INSTDIR\Uninstall.exe"

  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "${APP_NAME}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "Publisher" "${PUBLISHER}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\${APP_EXE}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1
SectionEnd

; --- Uninstaller --------------------------------------------------------------

Section "Uninstall"
  Delete "$INSTDIR\${APP_EXE}"
  Delete "$INSTDIR\libcrypto-4-x64.dll"
  Delete "$INSTDIR\libssl-4-x64.dll"
  Delete "$INSTDIR\OpenAL32.dll"
  Delete "$INSTDIR\OpenAL-Soft-LICENSE.txt"
  Delete "$INSTDIR\vcruntime140.dll"
  Delete "$INSTDIR\vcruntime140_1.dll"
  Delete "$INSTDIR\msvcp140.dll"
  Delete "$INSTDIR\msvcp140_atomic_wait.dll"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir /r "$INSTDIR\resources"
  RMDir /r "$INSTDIR\layouts"
  ; saves/mods/logs/screenshots keep user data — plain RMDir only removes
  ; them while empty, so worlds and logs survive an uninstall.
  RMDir "$INSTDIR\mods"
  RMDir "$INSTDIR\saves"
  RMDir "$INSTDIR\logs"
  RMDir "$INSTDIR\screenshots"
  RMDir "$INSTDIR"

  Delete "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk"
  Delete "$SMPROGRAMS\${APP_NAME}\Uninstall.lnk"
  RMDir "$SMPROGRAMS\${APP_NAME}"

  DeleteRegKey HKCU "${UNINSTALL_KEY}"
SectionEnd
