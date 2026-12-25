Unicode true
RequestExecutionLevel user

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"

!ifndef PRODUCT_VERSION
  !define PRODUCT_VERSION "1.0.2.7"
!endif
!ifndef FILE_VERSION
  !define FILE_VERSION "1.0.2.7"
!endif
!ifndef SOURCE_DIR
  !define SOURCE_DIR "..\build\bin\Release"
!endif
!ifndef OUTPUT_DIR
  !define OUTPUT_DIR "..\dist"
!endif

!define PRODUCT_NAME "MediaPeek"
!define PRODUCT_PUBLISHER "MediaPeek"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\MediaPeek"
!define APP_ICON "..\src\app\assets\mediapeek.ico"
!define MUI_ICON "${APP_ICON}"
!define MUI_UNICON "${APP_ICON}"
Icon "${APP_ICON}"
UninstallIcon "${APP_ICON}"

Name "${PRODUCT_NAME}"
OutFile "${OUTPUT_DIR}\MediaPeekSetup.exe"
InstallDir "$LOCALAPPDATA\Programs\MediaPeek"
InstallDirRegKey HKCU "${UNINSTALL_KEY}" "InstallLocation"
SetCompressor /SOLID lzma
CRCCheck on

VIProductVersion "${FILE_VERSION}"
VIAddVersionKey "ProductName" "${PRODUCT_NAME}"
VIAddVersionKey "FileDescription" "${PRODUCT_NAME} 安装程序"
VIAddVersionKey "CompanyName" "${PRODUCT_PUBLISHER}"
VIAddVersionKey "ProductVersion" "${PRODUCT_VERSION}"
VIAddVersionKey "FileVersion" "${PRODUCT_VERSION}"
VIAddVersionKey "LegalCopyright" "MediaPeek"

!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_NOAUTOCLOSE
!define MUI_FINISHPAGE_TEXT "MediaPeek 已安装完成。$\r$\n$\r$\n提示：若将 MediaPeek 设为默认播放器，Windows 会在音频文件缩略图右下角叠加本应用图标角标；卸载后系统可能仍指向已删除的关联项，此时双击音频文件会回落到“打开方式”选择。"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "SimpChinese"

Section "MediaPeek" SecMain
  SetShellVarContext current

  DetailPrint "正在结束已运行的 MediaPeek…"
  nsExec::Exec '"$SYSDIR\taskkill.exe" /IM MediaPeek.exe /F'
  Pop $0
  Sleep 300

  SetOutPath "$INSTDIR"
  File "${SOURCE_DIR}\MediaPeek.exe"
  ; 清理旧版平铺在安装目录根部的运行库与许可证，避免升级后残留。
  Delete "$INSTDIR\libmpv-2.dll"
  Delete "$INSTDIR\libmpv-NOTICE.txt"
  Delete "$INSTDIR\libmpv-LICENSE-LGPL-2.1.txt"
  Delete "$INSTDIR\jpeg-turbo-LICENSE.md"
  Delete "$INSTDIR\jpeg-turbo-README.ijg"
  Delete "$INSTDIR\avcodec-63.dll"
  Delete "$INSTDIR\avfilter-12.dll"
  Delete "$INSTDIR\avformat-63.dll"
  Delete "$INSTDIR\avutil-61.dll"
  Delete "$INSTDIR\libwinpthread-1.dll"
  Delete "$INSTDIR\swresample-7.dll"
  Delete "$INSTDIR\swscale-10.dll"
  Delete "$INSTDIR\ffmpeg-LICENSE-LGPL-2.1.txt"
  Delete "$INSTDIR\ffmpeg-NOTICE.txt"
  Delete "$INSTDIR\ffmpeg-LICENSE-zlib.txt"
  Delete "$INSTDIR\ffmpeg-LICENSE-winpthreads.txt"

  SetOutPath "$INSTDIR\runtime"
  File "${SOURCE_DIR}\runtime\libmpv-2.dll"
  File "${SOURCE_DIR}\runtime\avcodec-63.dll"
  File "${SOURCE_DIR}\runtime\avfilter-12.dll"
  File "${SOURCE_DIR}\runtime\avformat-63.dll"
  File "${SOURCE_DIR}\runtime\avutil-61.dll"
  File "${SOURCE_DIR}\runtime\libwinpthread-1.dll"
  File "${SOURCE_DIR}\runtime\swresample-7.dll"
  File "${SOURCE_DIR}\runtime\swscale-10.dll"

  SetOutPath "$INSTDIR\licenses"
  File "${SOURCE_DIR}\licenses\libmpv-NOTICE.txt"
  File "${SOURCE_DIR}\licenses\libmpv-LICENSE-LGPL-2.1.txt"
  File "${SOURCE_DIR}\licenses\jpeg-turbo-LICENSE.md"
  File "${SOURCE_DIR}\licenses\jpeg-turbo-README.ijg"
  File "${SOURCE_DIR}\licenses\ffmpeg-LICENSE-LGPL-2.1.txt"
  File "${SOURCE_DIR}\licenses\ffmpeg-NOTICE.txt"
  File "${SOURCE_DIR}\licenses\ffmpeg-LICENSE-zlib.txt"
  File "${SOURCE_DIR}\licenses\ffmpeg-LICENSE-winpthreads.txt"

  SetOutPath "$INSTDIR"
  WriteUninstaller "$INSTDIR\Uninstall.exe"

  CreateDirectory "$SMPROGRAMS\MediaPeek"
  CreateShortcut "$SMPROGRAMS\MediaPeek\MediaPeek.lnk" "$INSTDIR\MediaPeek.exe" "" \
                 "$INSTDIR\MediaPeek.exe" 0

  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "EstimatedSize" $0
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "${PRODUCT_NAME}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${PRODUCT_VERSION}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\MediaPeek.exe,0"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1
SectionEnd

Section "Uninstall"
  SetShellVarContext current

  nsExec::Exec '"$SYSDIR\taskkill.exe" /IM MediaPeek.exe /F'
  Pop $0
  Sleep 300

  ${If} ${FileExists} "$INSTDIR\MediaPeek.exe"
    ClearErrors
    Delete "$INSTDIR\MediaPeek.exe"
    ${If} ${FileExists} "$INSTDIR\MediaPeek.exe"
      MessageBox MB_ICONSTOP|MB_OK "MediaPeek 正在运行或文件被占用，请关闭后重试卸载。"
      Abort
    ${EndIf}
  ${EndIf}

  Delete "$SMPROGRAMS\MediaPeek\MediaPeek.lnk"
  RMDir "$SMPROGRAMS\MediaPeek"

  Delete "$INSTDIR\runtime\libmpv-2.dll"
  Delete "$INSTDIR\runtime\avcodec-63.dll"
  Delete "$INSTDIR\runtime\avfilter-12.dll"
  Delete "$INSTDIR\runtime\avformat-63.dll"
  Delete "$INSTDIR\runtime\avutil-61.dll"
  Delete "$INSTDIR\runtime\libwinpthread-1.dll"
  Delete "$INSTDIR\runtime\swresample-7.dll"
  Delete "$INSTDIR\runtime\swscale-10.dll"
  RMDir "$INSTDIR\runtime"
  Delete "$INSTDIR\licenses\libmpv-NOTICE.txt"
  Delete "$INSTDIR\licenses\libmpv-LICENSE-LGPL-2.1.txt"
  Delete "$INSTDIR\licenses\jpeg-turbo-LICENSE.md"
  Delete "$INSTDIR\licenses\jpeg-turbo-README.ijg"
  Delete "$INSTDIR\licenses\ffmpeg-LICENSE-LGPL-2.1.txt"
  Delete "$INSTDIR\licenses\ffmpeg-NOTICE.txt"
  Delete "$INSTDIR\licenses\ffmpeg-LICENSE-zlib.txt"
  Delete "$INSTDIR\licenses\ffmpeg-LICENSE-winpthreads.txt"
  RMDir "$INSTDIR\licenses"
  Delete "$INSTDIR\MediaPeek.exe"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"

  DeleteRegKey HKCU "Software\Classes\MediaPeek.Image"
  DeleteRegKey HKCU "Software\Classes\MediaPeek.Video"
  DeleteRegKey HKCU "Software\Classes\MediaPeek.Audio"
  DeleteRegKey HKCU "Software\Classes\Applications\MediaPeek.exe"
  DeleteRegKey HKCU "Software\MediaPeek\Capabilities"
  DeleteRegKey /ifempty HKCU "Software\MediaPeek"
  DeleteRegValue HKCU "Software\RegisteredApplications" "MediaPeek"

  DeleteRegValue HKCU "Software\Classes\.flac\OpenWithProgids" "MediaPeek.Audio"
  DeleteRegValue HKCU "Software\Classes\.mp3\OpenWithProgids" "MediaPeek.Audio"
  DeleteRegValue HKCU "Software\Classes\.m4a\OpenWithProgids" "MediaPeek.Audio"
  DeleteRegValue HKCU "Software\Classes\.ogg\OpenWithProgids" "MediaPeek.Audio"
  DeleteRegValue HKCU "Software\Classes\.opus\OpenWithProgids" "MediaPeek.Audio"
  DeleteRegValue HKCU "Software\Classes\.wav\OpenWithProgids" "MediaPeek.Audio"
  DeleteRegValue HKCU "Software\Classes\.wma\OpenWithProgids" "MediaPeek.Audio"

  DeleteRegValue HKCU "Software\Classes\.jpg\OpenWithProgids" "MediaPeek.Image"
  DeleteRegValue HKCU "Software\Classes\.jpeg\OpenWithProgids" "MediaPeek.Image"
  DeleteRegValue HKCU "Software\Classes\.jpe\OpenWithProgids" "MediaPeek.Image"
  DeleteRegValue HKCU "Software\Classes\.jfif\OpenWithProgids" "MediaPeek.Image"
  DeleteRegValue HKCU "Software\Classes\.png\OpenWithProgids" "MediaPeek.Image"
  DeleteRegValue HKCU "Software\Classes\.gif\OpenWithProgids" "MediaPeek.Image"
  DeleteRegValue HKCU "Software\Classes\.webp\OpenWithProgids" "MediaPeek.Image"
  DeleteRegValue HKCU "Software\Classes\.bmp\OpenWithProgids" "MediaPeek.Image"
  DeleteRegValue HKCU "Software\Classes\.dib\OpenWithProgids" "MediaPeek.Image"
  DeleteRegValue HKCU "Software\Classes\.tif\OpenWithProgids" "MediaPeek.Image"
  DeleteRegValue HKCU "Software\Classes\.tiff\OpenWithProgids" "MediaPeek.Image"
  DeleteRegValue HKCU "Software\Classes\.ico\OpenWithProgids" "MediaPeek.Image"
  DeleteRegValue HKCU "Software\Classes\.avif\OpenWithProgids" "MediaPeek.Image"
  DeleteRegValue HKCU "Software\Classes\.heic\OpenWithProgids" "MediaPeek.Image"
  DeleteRegValue HKCU "Software\Classes\.heif\OpenWithProgids" "MediaPeek.Image"

  DeleteRegValue HKCU "Software\Classes\.mp4\OpenWithProgids" "MediaPeek.Video"
  DeleteRegValue HKCU "Software\Classes\.m4v\OpenWithProgids" "MediaPeek.Video"
  DeleteRegValue HKCU "Software\Classes\.mov\OpenWithProgids" "MediaPeek.Video"
  DeleteRegValue HKCU "Software\Classes\.mkv\OpenWithProgids" "MediaPeek.Video"
  DeleteRegValue HKCU "Software\Classes\.webm\OpenWithProgids" "MediaPeek.Video"
  DeleteRegValue HKCU "Software\Classes\.avi\OpenWithProgids" "MediaPeek.Video"
  DeleteRegValue HKCU "Software\Classes\.wmv\OpenWithProgids" "MediaPeek.Video"
  DeleteRegValue HKCU "Software\Classes\.flv\OpenWithProgids" "MediaPeek.Video"
  DeleteRegValue HKCU "Software\Classes\.ts\OpenWithProgids" "MediaPeek.Video"
  DeleteRegValue HKCU "Software\Classes\.m2ts\OpenWithProgids" "MediaPeek.Video"
  DeleteRegValue HKCU "Software\Classes\.mts\OpenWithProgids" "MediaPeek.Video"
  DeleteRegValue HKCU "Software\Classes\.mpg\OpenWithProgids" "MediaPeek.Video"
  DeleteRegValue HKCU "Software\Classes\.mpeg\OpenWithProgids" "MediaPeek.Video"

  DeleteRegKey HKCU "${UNINSTALL_KEY}"
SectionEnd
