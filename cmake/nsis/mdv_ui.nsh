; mdv installer look: one borderless page area in mdv's own colours (GitHub-like
; dark / light, the same as mdv's preview and title bar), Open Sans from mdv's
; fonts, mdv's icon, flat rounded buttons and check boxes, a thin accent
; progress bar. Follows the Windows app theme (light / dark).
;
; How: every control of the stock NSIS window (buttons, lines, branding) is
; hidden and the page area is stretched over the whole client area; each page
; then draws its own header, body and footer with nsDialogs. The footer
; buttons are labels (SS_NOTIFY) that step the wizard with
; WM_NOTIFY_OUTER_NEXT, so Enter (Next) and Esc (Cancel) still work.
;
; Layout is in logical pixels of a 600 x 420 client area, scaled by the
; system DPI.

!include "LogicLib.nsh"
!include "nsDialogs.nsh"
!include "WinMessages.nsh"

; Colours, from mdv's src/view/theme.h (THEME_DARK / THEME_LIGHT). SetCtlColors
; takes them at compile time, so every use picks one of the two sets.
!define D_BG     0D1117
!define D_SURF   161B22 ; mdv's title bar (code_bg)
!define D_RULE   30363D
!define D_TEXT   E6EDF3
!define D_MUTED  9DA7B3
!define D_ACC    478BE6
!define D_ACCH   6CA4F0
!define D_ONACC  FFFFFF
!define D_BTN    21262D
!define D_BTNH   30363D
!define D_BOX    6E7681
!define L_BG     FFFFFF
!define L_SURF   F6F8FA
!define L_RULE   D1D9E0
!define L_TEXT   1F2328
!define L_MUTED  59636E
!define L_ACC    0969DA
!define L_ACCH   0757BA
!define L_ONACC  FFFFFF
!define L_BTN    E6EAEF
!define L_BTNH   D5DBE1
!define L_BOX    8C959F
; The same as COLORREF (0x00BBGGRR) for the title bar and the progress bar.
!define D_SURF_REF 0x00221B16
!define D_TEXT_REF 0x00F3EDE6
!define D_ACC_REF  0x00E68B47
!define D_RULE_REF 0x003D3630
!define L_SURF_REF 0x00FAF8F6
!define L_TEXT_REF 0x0028231F
!define L_ACC_REF  0x00DA6909
!define L_RULE_REF 0x00E0D9D1

!define MDV_LW 600
!define MDV_LH 420
!define MDV_CHECK "${U+E73E}" ; CheckMark in Segoe MDL2 Assets / Segoe Fluent Icons

Var mdvLight
Var mdvDpi
Var mdvW
Var mdvH
Var mdvFace
Var mdvFaceMed
Var mdvWeightMed
Var mdvFontsAdded
Var mdvFontBody
Var mdvFontSmall
Var mdvFontHead
Var mdvFontTitle
Var mdvFontBtn
Var mdvFontGlyph
Var mdvHIcon
Var mdvIconPx
Var mdvDlg
Var mdvPage
Var mdvEdit
Var mdvBtnPri
Var mdvBtnSec
Var mdvBtnAlt
Var mdvHover
Var mdvHdrTitle
Var mdvHdrSub
Var mdvFooterNote
Var mdvBtnPriText
Var mdvBtnSecText
Var mdvTgO1
Var mdvTgO2
Var mdvTgO3
Var mdvTgO4
Var mdvTgO5
Var mdvTgI1
Var mdvTgI2
Var mdvTgI3
Var mdvTgI4
Var mdvTgI5
Var mdvProg     ; our progress bar on the install page (0 before it shows, and in /S)
Var mdvProgPos
Var mdvStepText ; the line under the title: what is being done now

!macro MDV_COLORS h fg bg
  ${If} $mdvLight = 1
    SetCtlColors ${h} ${L_${fg}} ${L_${bg}}
  ${Else}
    SetCtlColors ${h} ${D_${fg}} ${D_${bg}}
  ${EndIf}
!macroend

!macro MDV_SCALE out v
  IntOp ${out} ${v} * $mdvDpi
  IntOp ${out} ${out} / 96
!macroend

; nsDialogs control at logical x y w h. Uses $R6-$R9.
!macro MDV_CREATE out class style x y w h text
  !insertmacro MDV_SCALE $R6 ${x}
  !insertmacro MDV_SCALE $R7 ${y}
  !insertmacro MDV_SCALE $R8 ${w}
  !insertmacro MDV_SCALE $R9 ${h}
  nsDialogs::CreateControl ${class} ${style} 0 $R6 $R7 $R8 $R9 `${text}`
  Pop ${out}
!macroend

; Static text (or a plain coloured block when text is ""). extra: more SS_ styles.
!macro MDV_LABEL out x y w h text font fg bg extra
  !insertmacro MDV_CREATE ${out} STATIC "${DEFAULT_STYLES}|0x180|${extra}" ${x} ${y} ${w} ${h} `${text}`
  !insertmacro MDV_COLORS ${out} ${fg} ${bg}
  SendMessage ${out} ${WM_SETFONT} ${font} 1
!macroend

!macro MDV_EDIT out x y w h text
  !insertmacro MDV_CREATE ${out} EDIT "${DEFAULT_STYLES}|${WS_TABSTOP}|${ES_AUTOHSCROLL}" ${x} ${y} ${w} ${h} `${text}`
  !insertmacro MDV_COLORS ${out} TEXT SURF
  SendMessage ${out} ${WM_SETFONT} $mdvFontBody 1
!macroend

; Rounded corners (logical w h radius). Uses $R6-$R9.
!macro MDV_ROUND h w hh r
  !insertmacro MDV_SCALE $R6 ${w}
  !insertmacro MDV_SCALE $R7 ${hh}
  !insertmacro MDV_SCALE $R8 ${r}
  IntOp $R6 $R6 + 1
  IntOp $R7 $R7 + 1
  IntOp $R8 $R8 * 2
  System::Call 'gdi32::CreateRoundRectRgn(i 0, i 0, i R6, i R7, i R8, i R8) p .R9'
  System::Call 'user32::SetWindowRgn(p ${h}, p R9, i 1)'
!macroend

; Behind its siblings (background blocks).
!macro MDV_TO_BOTTOM h
  System::Call 'user32::SetWindowPos(p ${h}, p 1, i 0, i 0, i 0, i 0, i 0x13)'
!macroend

; Flat button: a centred label that reacts to clicks and hover.
!macro MDV_BUTTON out x y w h text callback
  !insertmacro MDV_CREATE ${out} STATIC "${DEFAULT_STYLES}|0x381" ${x} ${y} ${w} ${h} `${text}`
  SendMessage ${out} ${WM_SETFONT} $mdvFontBtn 1
  !insertmacro MDV_ROUND ${out} ${w} ${h} 6
  ${NSD_OnClick} ${out} ${callback}
  StrCpy $R3 ${out}
  Call ${MDV_UN}mdvPaintButton
!macroend

; Check box n (1-5, state in $mdvOpt<n>): a rounded box with a check mark and
; its text; a click on either toggles it.
!macro MDV_TOGGLE n x y text
  !define /math _MDV_X2 ${x} + 2
  !define /math _MDV_Y2 ${y} + 2
  !define /math _MDV_XT ${x} + 30
  !define /math _MDV_YT ${y} - 3
  !insertmacro MDV_CREATE $mdvTgI${n} STATIC "${DEFAULT_STYLES}|0x381" ${_MDV_X2} ${_MDV_Y2} 16 16 ""
  SendMessage $mdvTgI${n} ${WM_SETFONT} $mdvFontGlyph 1
  !insertmacro MDV_ROUND $mdvTgI${n} 16 16 3
  !insertmacro MDV_CREATE $mdvTgO${n} STATIC "${DEFAULT_STYLES}|0x180" ${x} ${y} 20 20 ""
  !insertmacro MDV_ROUND $mdvTgO${n} 20 20 5
  !insertmacro MDV_TO_BOTTOM $mdvTgO${n}
  !insertmacro MDV_LABEL $R5 ${_MDV_XT} ${_MDV_YT} 530 26 `${text}` $mdvFontBody TEXT BG 0x200
  nsDialogs::SetUserData $mdvTgI${n} ${n}
  nsDialogs::SetUserData $mdvTgO${n} ${n}
  nsDialogs::SetUserData $R5 ${n}
  ${NSD_OnClick} $mdvTgI${n} ${MDV_UN}mdvToggleClick
  ${NSD_OnClick} $mdvTgO${n} ${MDV_UN}mdvToggleClick
  ${NSD_OnClick} $R5 ${MDV_UN}mdvToggleClick
  StrCpy $R0 ${n}
  Call ${MDV_UN}mdvPaintToggle
  !undef _MDV_X2
  !undef _MDV_Y2
  !undef _MDV_XT
  !undef _MDV_YT
!macroend

; In a Section: !insertmacro MDV_STEP "" 40 "Adding mdv to PATH" ("un." in the
; uninstaller).
!macro MDV_STEP un pct text
  Push ${pct}
  Push `${text}`
  Call ${un}mdvStep
!macroend

; Everything below exists twice: for the installer ("") and the uninstaller ("un.").
!macro MDV_UI un
!define MDV_UN "${un}"

Function ${un}mdvInit
  StrCpy $mdvFace "Segoe UI"
  StrCpy $mdvFaceMed "Segoe UI"
  StrCpy $mdvWeightMed 600
  StrCpy $mdvFontsAdded 0
  ${IfNot} ${Silent}
    InitPluginsDir
    File "/oname=$PLUGINSDIR\mdv.ico" "${MDV_ICON}"
    File "/oname=$PLUGINSDIR\OpenSans-Regular.ttf" "${MDV_FONT_REGULAR}"
    File "/oname=$PLUGINSDIR\OpenSans-SemiBold.ttf" "${MDV_FONT_MEDIUM}"
    ; Private to this process: nothing is installed system-wide.
    System::Call 'gdi32::AddFontResourceExW(w "$PLUGINSDIR\OpenSans-Regular.ttf", i 0x10, p 0) i .r0'
    System::Call 'gdi32::AddFontResourceExW(w "$PLUGINSDIR\OpenSans-SemiBold.ttf", i 0x10, p 0) i .r1'
    ${If} $0 > 0
    ${AndIf} $1 > 0
      StrCpy $mdvFace "Open Sans"
      StrCpy $mdvFaceMed "Open Sans SemiBold"
      StrCpy $mdvWeightMed 400
      StrCpy $mdvFontsAdded 1
    ${EndIf}
  ${EndIf}
FunctionEnd

Function ${un}mdvInitWindow
  ; Light or dark, like Windows apps.
  ClearErrors
  ReadRegDWORD $0 HKCU "Software\Microsoft\Windows\CurrentVersion\Themes\Personalize" "AppsUseLightTheme"
  ${If} ${Errors}
    StrCpy $mdvLight 1
  ${ElseIf} $0 = 0
    StrCpy $mdvLight 0
  ${Else}
    StrCpy $mdvLight 1
  ${EndIf}

  StrCpy $0 0
  System::Call 'user32::GetDpiForWindow(p $HWNDPARENT) i .r0'
  ${If} $0 < 96
    System::Call 'user32::GetDC(p 0) p .r1'
    System::Call 'gdi32::GetDeviceCaps(p r1, i 90) i .r0'
    System::Call 'user32::ReleaseDC(p 0, p r1)'
  ${EndIf}
  ${If} $0 < 96
    StrCpy $0 96
  ${EndIf}
  StrCpy $mdvDpi $0

  CreateFont $mdvFontBody $mdvFace 10 400
  CreateFont $mdvFontSmall $mdvFace 9 400
  CreateFont $mdvFontHead $mdvFaceMed 16 $mdvWeightMed
  CreateFont $mdvFontTitle $mdvFaceMed 22 $mdvWeightMed
  CreateFont $mdvFontBtn $mdvFaceMed 10 $mdvWeightMed
  CreateFont $mdvFontGlyph "Segoe MDL2 Assets" 9 400

  ; Window size: client area MDV_LW x MDV_LH, centred on the work area.
  System::Call '*(i, i, i, i) p .r8'
  System::Call 'user32::GetWindowRect(p $HWNDPARENT, p r8)'
  System::Call '*$8(i .r0, i .r1, i .r2, i .r3)'
  System::Call 'user32::GetClientRect(p $HWNDPARENT, p r8)'
  System::Call '*$8(i .r9, i .r9, i .r4, i .r5)'
  IntOp $6 $2 - $0
  IntOp $6 $6 - $4
  IntOp $7 $3 - $1
  IntOp $7 $7 - $5
  !insertmacro MDV_SCALE $mdvW ${MDV_LW}
  !insertmacro MDV_SCALE $mdvH ${MDV_LH}
  IntOp $6 $6 + $mdvW
  IntOp $7 $7 + $mdvH
  System::Call 'user32::SystemParametersInfoW(i 0x30, i 0, p r8, i 0)'
  System::Call '*$8(i .r0, i .r1, i .r2, i .r3)'
  System::Free $8
  IntOp $2 $2 - $0
  IntOp $2 $2 - $6
  IntOp $2 $2 / 2
  IntOp $2 $2 + $0
  IntOp $3 $3 - $1
  IntOp $3 $3 - $7
  IntOp $3 $3 / 2
  IntOp $3 $3 + $1
  System::Call 'user32::SetWindowPos(p $HWNDPARENT, p 0, i r2, i r3, i r6, i r7, i 0x14)'

  ; The page area covers the whole client area.
  GetDlgItem $0 $HWNDPARENT 1018
  System::Call 'user32::SetWindowPos(p r0, p 0, i 0, i 0, i $mdvW, i $mdvH, i 0x14)'
  Call ${un}mdvHideOuter
  !insertmacro MDV_COLORS $HWNDPARENT TEXT BG

  ; Title bar in the header's colour, like mdv's own (Windows 11; dark mode
  ; from Windows 10 20H1).
  ${If} $mdvLight = 0
    System::Call 'dwmapi::DwmSetWindowAttribute(p $HWNDPARENT, i 20, *i 1, i 4)'
    System::Call 'dwmapi::DwmSetWindowAttribute(p $HWNDPARENT, i 35, *i ${D_SURF_REF}, i 4)'
    System::Call 'dwmapi::DwmSetWindowAttribute(p $HWNDPARENT, i 36, *i ${D_TEXT_REF}, i 4)'
  ${Else}
    System::Call 'dwmapi::DwmSetWindowAttribute(p $HWNDPARENT, i 35, *i ${L_SURF_REF}, i 4)'
    System::Call 'dwmapi::DwmSetWindowAttribute(p $HWNDPARENT, i 36, *i ${L_TEXT_REF}, i 4)'
  ${EndIf}

  ; mdv's pixel-art icon at an exact size from the .ico (64 or 128), so it
  ; stays sharp.
  !insertmacro MDV_SCALE $0 64
  ${If} $0 >= 128
    StrCpy $0 128
  ${Else}
    StrCpy $0 64
  ${EndIf}
  StrCpy $mdvIconPx $0
  System::Call 'user32::LoadImageW(p 0, w "$PLUGINSDIR\mdv.ico", i 1, i r0, i r0, i 0x10) p .r1'
  StrCpy $mdvHIcon $1
FunctionEnd

Function ${un}mdvCleanup
  ${If} $mdvFontsAdded = 1
    System::Call 'gdi32::DeleteObject(p $mdvFontBody)'
    System::Call 'gdi32::DeleteObject(p $mdvFontSmall)'
    System::Call 'gdi32::DeleteObject(p $mdvFontHead)'
    System::Call 'gdi32::DeleteObject(p $mdvFontTitle)'
    System::Call 'gdi32::DeleteObject(p $mdvFontBtn)'
    System::Call 'gdi32::RemoveFontResourceExW(w "$PLUGINSDIR\OpenSans-Regular.ttf", i 0x10, p 0)'
    System::Call 'gdi32::RemoveFontResourceExW(w "$PLUGINSDIR\OpenSans-SemiBold.ttf", i 0x10, p 0)'
  ${EndIf}
  ${If} $mdvHIcon != 0
  ${AndIf} $mdvHIcon != ""
    System::Call 'user32::DestroyIcon(p $mdvHIcon)'
  ${EndIf}
FunctionEnd

; Hide the stock window's own controls (NSIS shows some again on page changes).
Function ${un}mdvHideOuter
  System::Call 'user32::GetWindow(p $HWNDPARENT, i 5) p .r0'
  ${DoWhile} $0 != 0
    System::Call 'user32::GetDlgCtrlID(p r0) i .r1'
    System::Call 'user32::GetClassNameW(p r0, w .r2, i 64)'
    ${If} $1 != 1018
    ${AndIf} $2 != "#32770"
      ShowWindow $0 ${SW_HIDE}
    ${EndIf}
    System::Call 'user32::GetWindow(p r0, i 2) p .r0'
  ${Loop}
FunctionEnd

Function ${un}mdvPageBegin
  StrCpy $mdvPage ""
  StrCpy $mdvBtnPri 0
  StrCpy $mdvBtnSec 0
  StrCpy $mdvBtnAlt 0
  StrCpy $mdvHover 0
  Call ${un}mdvHideOuter
  nsDialogs::Create 1018
  Pop $mdvDlg
  ${If} $mdvDlg == error
    Abort
  ${EndIf}
  !insertmacro MDV_COLORS $mdvDlg TEXT BG
FunctionEnd

Function ${un}mdvPageShow
  ${NSD_CreateTimer} ${un}mdvHoverTick 50
  nsDialogs::Show
FunctionEnd

Function ${un}mdvPageEnd
  ${NSD_KillTimer} ${un}mdvHoverTick
FunctionEnd

; Header band in the title bar colour: icon, $mdvHdrTitle, $mdvHdrSub.
Function ${un}mdvHeader
  !insertmacro MDV_SCALE $0 64
  IntOp $0 $0 - $mdvIconPx
  IntOp $0 $0 / 2
  !insertmacro MDV_SCALE $1 28
  IntOp $0 $0 + $1
  !insertmacro MDV_SCALE $1 88
  IntOp $1 $1 - $mdvIconPx
  IntOp $1 $1 / 2
  nsDialogs::CreateControl STATIC "${DEFAULT_STYLES}|0x3" 0 $0 $1 $mdvIconPx $mdvIconPx ""
  Pop $2
  SendMessage $2 0x170 $mdvHIcon 0 ; STM_SETICON
  !insertmacro MDV_COLORS $2 TEXT SURF
  !insertmacro MDV_LABEL $2 108 10 460 44 "$mdvHdrTitle" $mdvFontTitle TEXT SURF 0x200
  !insertmacro MDV_LABEL $2 110 52 470 22 "$mdvHdrSub" $mdvFontBody MUTED SURF 0x4000
  !insertmacro MDV_LABEL $2 0 88 ${MDV_LW} 1 "" $mdvFontSmall RULE RULE 0
  !insertmacro MDV_LABEL $2 0 0 ${MDV_LW} 88 "" $mdvFontSmall SURF SURF 0
  !insertmacro MDV_TO_BOTTOM $2
FunctionEnd

; Footer band: $mdvFooterNote on the left, $mdvBtnSecText / $mdvBtnPriText buttons.
Function ${un}mdvFooter
  !insertmacro MDV_LABEL $2 0 355 ${MDV_LW} 1 "" $mdvFontSmall RULE RULE 0
  !insertmacro MDV_LABEL $2 24 371 312 34 "$mdvFooterNote" $mdvFontSmall MUTED SURF 0x8200
  ${If} $mdvBtnSecText != ""
    !insertmacro MDV_BUTTON $mdvBtnSec 344 371 104 34 "$mdvBtnSecText" ${un}mdvSecondaryClick
  ${EndIf}
  !insertmacro MDV_BUTTON $mdvBtnPri 456 371 120 34 "$mdvBtnPriText" ${un}mdvPrimaryClick
  !insertmacro MDV_LABEL $2 0 356 ${MDV_LW} 64 "" $mdvFontSmall SURF SURF 0
  !insertmacro MDV_TO_BOTTOM $2
FunctionEnd

; In: $R3 = button. Colours for its kind and hover state.
Function ${un}mdvPaintButton
  ${If} $R3 == 0
    Return
  ${EndIf}
  ${If} $R3 == $mdvBtnPri
    ${If} $R3 == $mdvHover
      !insertmacro MDV_COLORS $R3 ONACC ACCH
    ${Else}
      !insertmacro MDV_COLORS $R3 ONACC ACC
    ${EndIf}
  ${Else}
    ${If} $R3 == $mdvHover
      !insertmacro MDV_COLORS $R3 TEXT BTNH
    ${Else}
      !insertmacro MDV_COLORS $R3 TEXT BTN
    ${EndIf}
  ${EndIf}
  System::Call 'user32::InvalidateRect(p R3, p 0, i 1)'
FunctionEnd

; In: $R3 = window, $R1 $R2 = screen point. Out: $R4 = 1 when inside.
Function ${un}mdvHit
  StrCpy $R4 0
  ${If} $R3 == 0
    Return
  ${EndIf}
  System::Call '*(i, i, i, i) p .R5'
  System::Call 'user32::GetWindowRect(p R3, p R5)'
  System::Call '*$R5(i .R6, i .R7, i .R8, i .R9)'
  System::Free $R5
  ${If} $R1 >= $R6
  ${AndIf} $R1 < $R8
  ${AndIf} $R2 >= $R7
  ${AndIf} $R2 < $R9
    StrCpy $R4 1
  ${EndIf}
FunctionEnd

Function ${un}mdvHoverTick
  System::Call '*(i, i) p .R5'
  System::Call 'user32::GetCursorPos(p R5)'
  System::Call '*$R5(i .R1, i .R2)'
  System::Free $R5
  StrCpy $R0 0
  StrCpy $R3 $mdvBtnPri
  Call ${un}mdvHit
  ${IfThen} $R4 = 1 ${|} StrCpy $R0 $R3 ${|}
  StrCpy $R3 $mdvBtnSec
  Call ${un}mdvHit
  ${IfThen} $R4 = 1 ${|} StrCpy $R0 $R3 ${|}
  StrCpy $R3 $mdvBtnAlt
  Call ${un}mdvHit
  ${IfThen} $R4 = 1 ${|} StrCpy $R0 $R3 ${|}
  ${If} $R0 != $mdvHover
    StrCpy $R3 $mdvHover
    StrCpy $mdvHover $R0
    Call ${un}mdvPaintButton
    StrCpy $R3 $mdvHover
    Call ${un}mdvPaintButton
  ${EndIf}
FunctionEnd

; In: $R0 = check box number.
Function ${un}mdvPaintToggle
  ${If} $R0 = 1
    StrCpy $R1 $mdvOpt1
    StrCpy $R2 $mdvTgO1
    StrCpy $R3 $mdvTgI1
  ${ElseIf} $R0 = 2
    StrCpy $R1 $mdvOpt2
    StrCpy $R2 $mdvTgO2
    StrCpy $R3 $mdvTgI2
  ${ElseIf} $R0 = 3
    StrCpy $R1 $mdvOpt3
    StrCpy $R2 $mdvTgO3
    StrCpy $R3 $mdvTgI3
  ${ElseIf} $R0 = 4
    StrCpy $R1 $mdvOpt4
    StrCpy $R2 $mdvTgO4
    StrCpy $R3 $mdvTgI4
  ${Else}
    StrCpy $R1 $mdvOpt5
    StrCpy $R2 $mdvTgO5
    StrCpy $R3 $mdvTgI5
  ${EndIf}
  ${If} $R1 = 1
    !insertmacro MDV_COLORS $R2 ACC ACC
    !insertmacro MDV_COLORS $R3 ONACC ACC
    SendMessage $R3 ${WM_SETTEXT} 0 "STR:${MDV_CHECK}"
  ${Else}
    !insertmacro MDV_COLORS $R2 BOX BOX
    !insertmacro MDV_COLORS $R3 BG BG
    SendMessage $R3 ${WM_SETTEXT} 0 "STR:"
  ${EndIf}
  System::Call 'user32::InvalidateRect(p R2, p 0, i 1)'
  System::Call 'user32::InvalidateRect(p R3, p 0, i 1)'
FunctionEnd

Function ${un}mdvToggleClick
  Pop $0
  nsDialogs::GetUserData $0
  Pop $R0
  ${If} $R0 = 1
    IntOp $mdvOpt1 1 - $mdvOpt1
  ${ElseIf} $R0 = 2
    IntOp $mdvOpt2 1 - $mdvOpt2
  ${ElseIf} $R0 = 3
    IntOp $mdvOpt3 1 - $mdvOpt3
  ${ElseIf} $R0 = 4
    IntOp $mdvOpt4 1 - $mdvOpt4
  ${ElseIf} $R0 = 5
    IntOp $mdvOpt5 1 - $mdvOpt5
  ${EndIf}
  Call ${un}mdvPaintToggle
FunctionEnd

; Progress page: icon, a title, the current step and a thin accent bar.
Function ${un}mdvInstShow
  Call ${un}mdvHideOuter
  FindWindow $mdvDlg "#32770" "" $HWNDPARENT
  ; NSIS makes this page its template's size (266 x 130 dialog units),
  ; about the top two thirds of our window: anything placed lower (the
  ; step line, the bar) was clipped away. Stretch it over the whole window.
  System::Call 'user32::SetWindowPos(p $mdvDlg, p 0, i 0, i 0, i $mdvW, i $mdvH, i 0x14)'
  !insertmacro MDV_COLORS $mdvDlg TEXT BG
  GetDlgItem $0 $mdvDlg 1031 ; the template's own small icon, top left
  ShowWindow $0 ${SW_HIDE}
  GetDlgItem $0 $mdvDlg 1016 ; details list
  ShowWindow $0 ${SW_HIDE}
  GetDlgItem $0 $mdvDlg 1027 ; "Show details"
  ShowWindow $0 ${SW_HIDE}

  IntOp $2 $mdvW - $mdvIconPx
  IntOp $2 $2 / 2
  !insertmacro MDV_SCALE $3 84
  System::Call 'user32::CreateWindowExW(i 0, w "STATIC", w "", i 0x50000003, i r2, i r3, i $mdvIconPx, i $mdvIconPx, p $mdvDlg, p 0, p 0, p 0) p .r0'
  SendMessage $0 0x170 $mdvHIcon 0
  !insertmacro MDV_COLORS $0 TEXT BG

  !if "${un}" == "un."
    StrCpy $1 "Removing mdv"
  !else
    StrCpy $1 "Installing mdv"
  !endif
  !insertmacro MDV_SCALE $3 172
  !insertmacro MDV_SCALE $4 40
  System::Call 'user32::CreateWindowExW(i 0, w "STATIC", w r1, i 0x50000281, i 0, i r3, i $mdvW, i r4, p $mdvDlg, p 0, p 0, p 0) p .r0'
  SendMessage $0 ${WM_SETFONT} $mdvFontHead 1
  !insertmacro MDV_COLORS $0 TEXT BG

  ; NSIS's own status line and bar are hidden: its bar moves by script
  ; lines, so a quick install jumps from empty to full in a blink. Ours is
  ; moved by the section (MDV_STEP), one named step at a time.
  GetDlgItem $0 $mdvDlg 1006
  ShowWindow $0 ${SW_HIDE}
  GetDlgItem $0 $mdvDlg 1004
  ShowWindow $0 ${SW_HIDE}

  !insertmacro MDV_SCALE $2 48
  !insertmacro MDV_SCALE $3 224
  !insertmacro MDV_SCALE $4 504
  !insertmacro MDV_SCALE $5 24
  ; SS_CENTER | SS_NOPREFIX | SS_ENDELLIPSIS
  System::Call 'user32::CreateWindowExW(i 0, w "STATIC", w "Starting", i 0x50004081, i r2, i r3, i r4, i r5, p $mdvDlg, p 0, p 0, p 0) p .r0'
  SendMessage $0 ${WM_SETFONT} $mdvFontBody 1
  !insertmacro MDV_COLORS $0 MUTED BG
  StrCpy $mdvStepText $0

  ; Unthemed (so it takes our colours), smooth, rounded, 0-100.
  !insertmacro MDV_SCALE $2 96
  !insertmacro MDV_SCALE $3 264
  !insertmacro MDV_SCALE $4 408
  !insertmacro MDV_SCALE $5 8
  System::Call 'user32::CreateWindowExW(i 0, w "msctls_progress32", w "", i 0x50000001, i r2, i r3, i r4, i r5, p $mdvDlg, p 0, p 0, p 0) p .r0'
  System::Call 'uxtheme::SetWindowTheme(p r0, w "", w "")'
  SendMessage $0 0x406 0 100 ; PBM_SETRANGE32
  ${If} $mdvLight = 1
    SendMessage $0 0x409 0 ${L_ACC_REF}  ; PBM_SETBARCOLOR
    SendMessage $0 0x2001 0 ${L_RULE_REF} ; PBM_SETBKCOLOR
  ${Else}
    SendMessage $0 0x409 0 ${D_ACC_REF}
    SendMessage $0 0x2001 0 ${D_RULE_REF}
  ${EndIf}
  !insertmacro MDV_ROUND $0 408 8 4
  StrCpy $mdvProgPos 0
  SendMessage $0 0x402 0 0 ; PBM_SETPOS
  StrCpy $mdvProg $0
FunctionEnd

; One install / uninstall step: show its text and slide the bar up to pct.
; Runs on the install thread; the window lives on the UI thread, which
; repaints while this one sleeps. Nothing to do in a silent install.
; Stack: pct, text (text on top). Keeps every register.
Function ${un}mdvStep
  Exch $R0 ; text
  Exch
  Exch $R1 ; pct
  ${If} $mdvProg != ""
  ${AndIf} $mdvProg != 0
    SendMessage $mdvStepText ${WM_SETTEXT} 0 "STR:$R0"
    ${DoWhile} $mdvProgPos < $R1
      IntOp $mdvProgPos $mdvProgPos + 3
      ${If} $mdvProgPos > $R1
        StrCpy $mdvProgPos $R1
      ${EndIf}
      SendMessage $mdvProg 0x402 $mdvProgPos 0 ; PBM_SETPOS
      Sleep 10
    ${Loop}
    ${If} $R1 >= 100
      Sleep 400 ; let the full bar be seen before the next page
    ${EndIf}
  ${EndIf}
  Pop $R1
  Pop $R0
FunctionEnd

!undef MDV_UN
!macroend
