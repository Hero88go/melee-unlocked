; Melee Unlocked as one Windows program: MeleeUnlocked-<release>-win64.exe (tools/package_windows_exe.sh builds it).
;
; The game is a portable folder: it keeps its settings, saves, replays and mods beside itself, and its updater writes
; new releases over that folder. This exe carries the whole Windows release folder (the same files as the win64 zip),
; unpacks it once into a folder of the player's own and starts the launcher from there:
;
;   %MELEE_UNLOCKED_HOME%, else %LOCALAPPDATA%\MeleeUnlocked\Game
;
; Not %LOCALAPPDATA%\MeleeUnlocked itself: the game keeps a launcher.ini there that every install on the computer shares
; (the last disc, main.cpp remember_iso), and it rewrites that file with only iso= on every start. A game folder there
; had its own launcher.ini rewritten too, so the launcher's choices (Source Port, the lobby beta, the language) were
; lost after each game. 1.0.78's exe used that folder; this one moves such an install into Game\ (MigrateTopLevel).
;
; It unpacks again only when it carries something newer than the folder has: a newer game version (the launcher's
; file version), or the same game version from a newer fork release (the .fork-release stamp it writes). When the
; launcher's own updater has already moved the folder past it, the folder is started as it is. Only program files are
; written: everything the player made (User\, Replays\, port-settings.ini, launcher.ini, Mods\ ...) is not in the
; release and stays. It also puts a "Melee Unlocked" shortcut in the Start menu that starts the folder directly.
;
;   MeleeUnlocked-<release>-win64.exe [launcher arguments]   start the launcher (arguments pass through)
;   MeleeUnlocked-<release>-win64.exe --reinstall             unpack again even if the folder is up to date
;   MeleeUnlocked-<release>-win64.exe --data-folder           open the folder in Explorer
;   MeleeUnlocked-<release>-win64.exe --reinstall --into=<folder>   the launcher updating its own copy
;
; makensis -DPAYLOAD=<release folder> -DFORK_VERSION=1.0.78 -DGAME_VERSION=1.0.76 -DOUTFILE=<exe> -DICON=<ico>
;          [-DEMPTY_DIRS=<nsh with CreateDirectory lines>] MeleeUnlocked.nsi

Unicode true
Target amd64-unicode   ; a 64-bit program, like the game it unpacks
ManifestDPIAware true
ManifestSupportedOS all
RequestExecutionLevel user
SetCompressor /SOLID /FINAL lzma
SetCompressorDictSize 64
CRCCheck on

!include LogicLib.nsh
!include FileFunc.nsh
!include WordFunc.nsh
!include TextFunc.nsh
!include x64.nsh

!ifndef PAYLOAD | FORK_VERSION | GAME_VERSION | OUTFILE | ICON
  !error "define PAYLOAD, FORK_VERSION, GAME_VERSION, OUTFILE and ICON"
!endif

!define LAUNCHER "MeleeUnlockedLauncher.exe"
!define STAMP ".fork-release"
!define UNINSTALLER "Uninstall Melee Unlocked.exe"
!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\MeleeUnlocked"
!ifndef PAYLOAD_KB
  !define PAYLOAD_KB 0
!endif

Name "Melee Unlocked ${FORK_VERSION}"
Caption "Melee Unlocked ${FORK_VERSION}"
OutFile "${OUTFILE}"
Icon "${ICON}"
BrandingText "Melee Unlocked ${FORK_VERSION}"
SubCaption 3 " "
SubCaption 4 " "
ShowInstDetails nevershow
AutoCloseWindow true
InstallDir "$LOCALAPPDATA\MeleeUnlocked\Game"

VIProductVersion "${FORK_VERSION}.0"
VIFileVersion "${FORK_VERSION}.0"
VIAddVersionKey "ProductName" "Melee Unlocked"
VIAddVersionKey "ProductVersion" "${FORK_VERSION}"
VIAddVersionKey "FileVersion" "${FORK_VERSION}"
VIAddVersionKey "FileDescription" "Melee Unlocked ${FORK_VERSION} (game ${GAME_VERSION})"
VIAddVersionKey "LegalCopyright" "GPL-3.0-or-later"

Var Data     ; the folder the game runs from
Var Args     ; what passes through to the launcher
Var Local    ; %LOCALAPPDATA%

Page instfiles

Function Launch
  SetOutPath $Data
  ClearErrors
  Exec '"$Data\${LAUNCHER}" $Args'
  ${If} ${Errors}
    MessageBox MB_ICONSTOP|MB_OK "Melee Unlocked could not start $Data\${LAUNCHER}."
  ${EndIf}
FunctionEnd

; $0: 1 when the folder needs this exe's files, else 0.
Function NeedsUnpack
  StrCpy $0 1
  ${IfNot} ${FileExists} "$Data\${LAUNCHER}"
    Return
  ${EndIf}
  ClearErrors
  GetDLLVersion "$Data\${LAUNCHER}" $1 $2
  ${If} ${Errors}
    Return
  ${EndIf}
  IntOp $3 $1 >> 16
  IntOp $4 $1 & 0xFFFF
  IntOp $5 $2 >> 16
  ${VersionCompare} "$3.$4.$5" "${GAME_VERSION}" $6   ; 0 same, 1 the folder's is newer, 2 this exe's is newer
  ${If} $6 == 1
    StrCpy $0 0
    Return
  ${ElseIf} $6 == 2
    Return
  ${EndIf}
  ; Same game version: which fork release unpacked it (none: an official copy, or a damaged one).
  StrCpy $7 ""
  ClearErrors
  FileOpen $8 "$Data\${STAMP}" r
  ${IfNot} ${Errors}
    FileRead $8 $7
    FileClose $8
    ${TrimNewLines} $7 $7
  ${EndIf}
  ${If} $7 == ""
    Return
  ${EndIf}
  ${VersionCompare} "$7" "${FORK_VERSION}" $6
  ${If} $6 != 2
    StrCpy $0 0
  ${EndIf}
FunctionEnd

; Files of a running launcher or game cannot be replaced: unpacking over them stopped at the first one with NSIS's
; Abort/Retry/Ignore box, half done (and a move out of the top folder left half the install behind). Asked first instead.
!macro FileInUse FOLDER FILE
  ${If} ${FileExists} "${FOLDER}\${FILE}"
    ClearErrors
    FileOpen $R6 "${FOLDER}\${FILE}" a   ; opened for writing, nothing written: fails while the program runs
    ${If} ${Errors}
      StrCpy $R7 "${FILE}"
    ${Else}
      FileClose $R6
    ${EndIf}
  ${EndIf}
!macroend
; $R8: the folder. Returns once nothing there is running; Cancel quits. A launcher that started this exe to update
; itself is still closing for a moment: that is waited for (10 s) before asking.
!macro WaitUntilClosedBody UN
  StrCpy $R5 0
  check_${UN}:
  StrCpy $R7 ""
  !insertmacro FileInUse $R8 "${LAUNCHER}"
  !insertmacro FileInUse $R8 "melee_source.exe"
  !insertmacro FileInUse $R8 "melee_source_compat.exe"
  !insertmacro FileInUse $R8 "melee_port.exe"
  !insertmacro FileInUse $R8 "melee_port_compat.exe"
  !insertmacro FileInUse $R8 "melee_game.dll"
  !insertmacro FileInUse $R8 "melee_game_compat.dll"
  ${If} $R7 != ""
  ${AndIf} $R5 < 20
    IntOp $R5 $R5 + 1
    Sleep 500
    Goto check_${UN}
  ${EndIf}
  ${If} $R7 != ""
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Melee Unlocked is running from $R8 ($R7 is in use).$\r$\n$\r$\nClose the launcher and the game, then press Retry." IDRETRY check_${UN}
    SetErrorLevel 1
    Quit
  ${EndIf}
!macroend
Function WaitUntilClosed
  !insertmacro WaitUntilClosedBody ""
FunctionEnd
Function un.WaitUntilClosed
  !insertmacro WaitUntilClosedBody "un"
FunctionEnd

; 1.0.78's exe unpacked into %LOCALAPPDATA%\MeleeUnlocked itself (its .fork-release stamp is there). Everything in it
; moves into Game\, the player's files included, except what belongs to that folder: the shared launcher.ini (only
; iso= is left of it, and Game\ starts a launcher.ini of its own, on the Source Port) and the updater's downloads\.
Function MigrateTopLevel
  StrCpy $R9 "$Local\MeleeUnlocked"
  ${IfNot} ${FileExists} "$R9\.fork-release"
  ${OrIfNot} ${FileExists} "$R9\${LAUNCHER}"
  ${OrIf} ${FileExists} "$Data\${LAUNCHER}"
    Return
  ${EndIf}
  StrCpy $R8 $R9
  Call WaitUntilClosed
  CreateDirectory $Data
  StrCpy $R2 ""
  FindFirst $R0 $R1 "$R9\*"
  ${DoWhile} $R1 != ""
    ${If} $R1 != "."
    ${AndIf} $R1 != ".."
    ${AndIf} $R1 != "Game"
    ${AndIf} $R1 != "downloads"
    ${AndIf} $R1 != "launcher.ini"
    ${AndIf} $R1 != "${STAMP}"   ; left behind, so Game\ is unpacked once more (and the Start menu shortcut redone)
      ClearErrors
      Rename "$R9\$R1" "$Data\$R1"
      ${If} ${Errors}
        StrCpy $R2 "$R2 $R1"
      ${EndIf}
    ${EndIf}
    FindNext $R0 $R1
  ${Loop}
  FindClose $R0
  Delete "$R9\${STAMP}"
  ${If} $R2 != ""
    MessageBox MB_ICONEXCLAMATION|MB_OK "Melee Unlocked moved its folder to $Data, but could not move:$R2.$\r$\nClose Melee Unlocked if it is running; you can move those from $R9 yourself."
  ${EndIf}
FunctionEnd

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP|MB_OK "Melee Unlocked needs 64-bit Windows."
    Abort
  ${EndIf}
  ReadEnvStr $Local LOCALAPPDATA   ; as the game reads it (and a test can point it elsewhere)
  ${If} $Local == ""
    StrCpy $Local $LOCALAPPDATA
  ${EndIf}
  ${GetParameters} $Args
  ReadEnvStr $Data MELEE_UNLOCKED_HOME
  ; --into=<folder>: the launcher of a copy this exe installed, updating that copy where it is (launcher_fork_update.h).
  ; Nothing else on that command line is for the launcher.
  ClearErrors
  ${GetOptions} $Args "--into=" $0
  ${IfNot} ${Errors}
  ${AndIf} $0 != ""
    StrCpy $Data $0
    ClearErrors
    ${GetOptions} $Args "--reinstall" $1
    ${If} ${Errors}
      StrCpy $Args ""
    ${Else}
      StrCpy $Args "--reinstall"   ; kept for the check below, which takes it out again
    ${EndIf}
  ${EndIf}
  ${If} $Data == ""
    StrCpy $Data "$Local\MeleeUnlocked\Game"
    Call MigrateTopLevel
  ${EndIf}
  StrCpy $INSTDIR $Data

  ClearErrors
  ${GetOptions} $Args "--data-folder" $0
  ${IfNot} ${Errors}
    CreateDirectory $Data
    ExecShell "open" "$Data"
    SetErrorLevel 0
    Quit
  ${EndIf}

  ClearErrors
  ${GetOptions} $Args "--reinstall" $0
  ${IfNot} ${Errors}
    ${WordReplace} $Args "--reinstall" "" "+" $Args
    Return   ; unpack
  ${EndIf}

  Call NeedsUnpack
  ${If} $0 == 0
    Call Launch
    SetErrorLevel 0   ; Abort would exit with 2
    Quit              ; nothing to unpack: no window
  ${EndIf}
FunctionEnd

Section
  SetDetailsPrint textonly
  DetailPrint "Unpacking Melee Unlocked ${FORK_VERSION} into $Data ..."
  SetDetailsPrint none
  StrCpy $R8 $Data
  Call WaitUntilClosed
  SetOutPath $Data
  SetOverwrite on
  File /r "${PAYLOAD}/*.*"
  !ifdef EMPTY_DIRS
    !include "${EMPTY_DIRS}"
  !endif
  FileOpen $0 "$Data\${STAMP}" w
  FileWrite $0 "${FORK_VERSION}$\r$\n"
  FileClose $0
  ; Settings > Apps (Programs and Features) for this user: no administrator needed.
  WriteUninstaller "$Data\${UNINSTALLER}"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayName" "Melee Unlocked"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayVersion" "${FORK_VERSION}"
  WriteRegStr HKCU "${UNINST_KEY}" "Publisher" "Hero88go/melee-unlocked"
  WriteRegStr HKCU "${UNINST_KEY}" "URLInfoAbout" "https://github.com/Hero88go/melee-unlocked/releases"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayIcon" "$Data\${LAUNCHER}"
  WriteRegStr HKCU "${UNINST_KEY}" "InstallLocation" "$Data"
  WriteRegStr HKCU "${UNINST_KEY}" "UninstallString" '"$Data\${UNINSTALLER}"'
  WriteRegStr HKCU "${UNINST_KEY}" "QuietUninstallString" '"$Data\${UNINSTALLER}" /S'
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoRepair" 1
  WriteRegDWORD HKCU "${UNINST_KEY}" "EstimatedSize" ${PAYLOAD_KB}
  CreateShortCut "$SMPROGRAMS\Melee Unlocked.lnk" "$Data\${LAUNCHER}" "" "$Data\${LAUNCHER}" 0 \
    SW_SHOWNORMAL "" "Melee Unlocked (installed by MeleeUnlocked-${FORK_VERSION}-win64.exe)"
  SetDetailsPrint textonly
  DetailPrint "Starting Melee Unlocked ..."
  Call Launch
SectionEnd

; ---- Uninstall (Settings > Apps, or "Uninstall Melee Unlocked.exe" in the folder) ----
; The release's own files go (the list tools/package_windows_exe.sh made from the payload). What the player made stays
; unless they say otherwise: saves (User\), replays, settings, mods, music packs.
UninstPage instfiles
Var UnAll

Function un.onInit
  StrCpy $UnAll 0
  IfSilent done
  MessageBox MB_YESNOCANCEL|MB_ICONQUESTION "Remove Melee Unlocked from $INSTDIR?$\r$\n$\r$\nYes: remove the game and keep your saves, replays, settings and mods in that folder.$\r$\nNo: remove everything in that folder, your saves and replays included.$\r$\nCancel: remove nothing." IDYES done IDNO all
  Abort
  all:
  StrCpy $UnAll 1
  done:
FunctionEnd

Section "Uninstall"
  StrCpy $R8 $INSTDIR
  Call un.WaitUntilClosed
  SetDetailsPrint textonly
  DetailPrint "Removing Melee Unlocked from $INSTDIR ..."
  SetDetailsPrint none
  ${If} $UnAll == 1
    SetOutPath $TEMP
    RMDir /r "$INSTDIR"
  ${Else}
    !ifdef PAYLOAD_FILES
      !include "${PAYLOAD_FILES}"
    !endif
    Delete "$INSTDIR\${STAMP}"
    Delete "$INSTDIR\launcher.log"
    Delete "$INSTDIR\${UNINSTALLER}"
    RMDir "$INSTDIR"   ; only when nothing of the player's is left
  ${EndIf}
  Delete "$SMPROGRAMS\Melee Unlocked.lnk"
  DeleteRegKey HKCU "${UNINST_KEY}"
  SetAutoClose true
SectionEnd
