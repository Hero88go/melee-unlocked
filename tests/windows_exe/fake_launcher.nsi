; A stand-in MeleeUnlockedLauncher.exe for tests/windows_exe/check.ps1: it carries file version ${V} (as the real
; launcher carries the game version) and appends "${V} args=[...]" to launched.txt beside itself.
;   makensis -DOUT=<exe> -DV=1.0.76 fake_launcher.nsi
Unicode true
Target amd64-unicode
RequestExecutionLevel user
SilentInstall silent
OutFile "${OUT}"
VIProductVersion "${V}.0"
VIFileVersion "${V}.0"
VIAddVersionKey "FileVersion" "${V}"
VIAddVersionKey "ProductName" "stand-in launcher"
!include FileFunc.nsh
Section
  ${GetParameters} $0
  FileOpen $1 "$EXEDIR\launched.txt" a
  FileSeek $1 0 END
  FileWrite $1 "${V} args=[$0]$\r$\n"
  FileClose $1
SectionEnd
