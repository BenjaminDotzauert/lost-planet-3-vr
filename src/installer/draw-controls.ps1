param([string]$Out, [string]$Lang = 'de')
function L([string]$de, [string]$en) { if ($Lang -eq 'en') { $en } else { $de } }
Add-Type -AssemblyName System.Drawing
$W = 1400; $H = 990
$bmp = New-Object Drawing.Bitmap $W, $H
$g = [Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode = 'AntiAlias'; $g.TextRenderingHint = 'AntiAliasGridFit'; $g.InterpolationMode = 'HighQualityBicubic'
$g.Clear([Drawing.Color]::FromArgb(250, 250, 248))

function C($r, $gg, $b, $a = 255) { [Drawing.Color]::FromArgb($a, $r, $gg, $b) }
$ink = C 30 32 36; $quiet = C 95 98 104; $line = C 150 153 158; $accent = C 46 120 220

# ---------- one controller of the Quest 3 (Touch Plus), seen from the front and a little above, like the product pictures; $m = +1 right hand, -1 left hand
# Shapes drawn after reference photos: a round dark face set in a light shell, a light handle bending down toward the other hand, the trigger under
# the front of the face on the inner side, and the grip button on the inner side of the handle.
function Draw-Controller([double]$ox, [double]$oy, [double]$m) {
  $st = $g.Save()
  $g.TranslateTransform($ox, $oy)
  if ($m -lt 0) { $g.ScaleTransform(-1, 1) }
  $edge = New-Object Drawing.Pen((C 150 152 158), 2)
  # trigger: as on the real controller a curved dark paddle hugging the underside of the face rim at the front, on the inner side
  $tp = New-Object Drawing.Drawing2D.GraphicsPath
  $tp.AddBezier(-150, 40, -168, 80, -160, 128, -128, 150); $tp.AddBezier(-128, 150, -112, 158, -100, 140, -104, 120)
  $tp.AddBezier(-104, 120, -120, 96, -120, 70, -100, 62); $tp.CloseFigure()
  $tb = New-Object Drawing.Drawing2D.LinearGradientBrush(([Drawing.PointF]::new(-168, 40)), ([Drawing.PointF]::new(-100, 158)), (C 110 113 120), (C 46 48 53))
  $g.FillPath($tb, $tp); $g.DrawPath((New-Object Drawing.Pen((C 30 31 35), 2)), $tp)  # handle: light shell, wide under the face, bending down and in
  $hp = New-Object Drawing.Drawing2D.GraphicsPath
  $hp.AddBezier(-82, 60, -96, 150, -128, 255, -124, 330)
  $hp.AddBezier(-124, 330, -120, 392, -52, 402, -36, 352)
  $hp.AddBezier(-36, 352, -12, 268, 58, 170, 104, 58)
  $hp.CloseFigure()
  $hb = New-Object Drawing.Drawing2D.LinearGradientBrush(([Drawing.PointF]::new(-110, 0)), ([Drawing.PointF]::new(110, 0)), (C 200 202 206), (C 200 202 206))
  $blend = New-Object Drawing.Drawing2D.ColorBlend 4
  $blend.Colors = @((C 176 178 184), (C 246 246 248), (C 226 227 230), (C 168 170 176)); $blend.Positions = @(0.0, 0.4, 0.72, 1.0)
  $hb.InterpolationColors = $blend
  $g.FillPath($hb, $hp); $g.DrawPath($edge, $hp)
  # grip button: as on the real controller a long rounded slot lying across the inner side of the handle, below the trigger
  $gp = New-Object Drawing.Drawing2D.GraphicsPath; $gx = -100; $gy = 178; $gw = 70; $gh = 30; $gr = 15
  $gp.AddArc($gx, $gy, $gr * 2, $gh, 90, 180); $gp.AddArc($gx + $gw - $gr * 2, $gy, $gr * 2, $gh, 270, 180); $gp.CloseFigure()
  $g.FillPath((New-Object Drawing.SolidBrush((C 120 122 128))), $gp)
  $gi = New-Object Drawing.Drawing2D.GraphicsPath; $gi.AddArc($gx + 4, $gy + 4, $gr * 2 - 8, $gh - 8, 90, 180); $gi.AddArc($gx + $gw - $gr * 2 + 4, $gy + 4, $gr * 2 - 8, $gh - 8, 270, 180); $gi.CloseFigure()
  $gb = New-Object Drawing.Drawing2D.LinearGradientBrush(([Drawing.PointF]::new(0, $gy)), ([Drawing.PointF]::new(0, $gy + $gh)), (C 238 239 241), (C 186 188 193))
  $g.FillPath($gb, $gi); $g.DrawPath((New-Object Drawing.Pen((C 100 102 108), 1.5)), $gp)  # head: light shell ring with its thickness, then the dark face
  $g.FillEllipse((New-Object Drawing.SolidBrush((C 170 172 178))), -158, -66, 316, 176)
  $sb = New-Object Drawing.Drawing2D.LinearGradientBrush(([Drawing.PointF]::new(0, -90)), ([Drawing.PointF]::new(0, 96)), (C 250 250 251), (C 206 208 212))
  $g.FillEllipse($sb, -158, -90, 316, 176); $g.DrawEllipse($edge, -158, -90, 316, 176)
  $fb = New-Object Drawing.Drawing2D.LinearGradientBrush(([Drawing.PointF]::new(0, -82)), ([Drawing.PointF]::new(0, 70)), (C 92 95 102), (C 44 46 51))
  $g.FillEllipse($fb, -146, -82, 292, 154); $g.DrawEllipse((New-Object Drawing.Pen((C 30 31 35), 1.5)), -146, -82, 292, 154)
  # thumbstick: base, stem, cap
  $g.FillEllipse((New-Object Drawing.SolidBrush((C 18 19 21))), -82, -32, 54, 30)
  $g.FillRectangle((New-Object Drawing.SolidBrush((C 30 31 35))), -66, -70, 22, 50)
  $g.FillEllipse((New-Object Drawing.SolidBrush((C 20 21 23))), -92, -88, 74, 40)
  $cb = New-Object Drawing.Drawing2D.LinearGradientBrush(([Drawing.PointF]::new(0, -98)), ([Drawing.PointF]::new(0, -60)), (C 110 114 122), (C 50 52 58))
  $g.FillEllipse($cb, -92, -98, 74, 40); $g.DrawEllipse((New-Object Drawing.Pen((C 150 154 162), 1.5)), -92, -98, 74, 40)
  # two face buttons and the menu button
  foreach ($b in @(@(25, -5), @(60, -45))) {
    $g.FillEllipse((New-Object Drawing.SolidBrush((C 14 14 16))), $b[0] - 24, $b[1] - 8, 48, 28)
    $bb = New-Object Drawing.Drawing2D.LinearGradientBrush(([Drawing.PointF]::new(0, $b[1] - 16)), ([Drawing.PointF]::new(0, $b[1] + 12)), (C 72 75 82), (C 34 36 40))
    $g.FillEllipse($bb, $b[0] - 24, $b[1] - 16, 48, 28); $g.DrawEllipse((New-Object Drawing.Pen((C 130 134 142), 1.5)), $b[0] - 24, $b[1] - 16, 48, 28)
  }
  $g.FillEllipse((New-Object Drawing.SolidBrush((C 16 16 18))), -14, 28, 30, 16)
  $g.Restore($st)
}Draw-Controller 470 330 -1
Draw-Controller 930 330 1

$fTitle = New-Object Drawing.Font('Segoe UI Semibold', 30, [Drawing.GraphicsUnit]::Pixel)
$fName = New-Object Drawing.Font('Segoe UI Semibold', 22, [Drawing.GraphicsUnit]::Pixel)
$fAct = New-Object Drawing.Font('Segoe UI', 19, [Drawing.GraphicsUnit]::Pixel)
$fLetter = New-Object Drawing.Font('Segoe UI Semibold', 17, [Drawing.GraphicsUnit]::Pixel)
$bInk = New-Object Drawing.SolidBrush $ink; $bQuiet = New-Object Drawing.SolidBrush $quiet; $bWhite = New-Object Drawing.SolidBrush ([Drawing.Color]::White)
$g.DrawString((L 'Steuerung mit den Quest-Controllern' 'Controls with the Quest controllers'), $fTitle, $bInk, 40, 28)

# letters on the face buttons (positions: controller origin + local point, x mirrored for the left hand)
$sf = New-Object Drawing.StringFormat; $sf.Alignment = 'Center'; $sf.LineAlignment = 'Center'
function Letter([double]$ox, [double]$oy, [double]$m, [double]$lx, [double]$ly, [string]$t) { $g.DrawString($t, $fLetter, $bWhite, (New-Object Drawing.RectangleF(($ox + $m * $lx - 20), ($oy + $ly - 14), 40, 28)), $sf) }
Letter 470 330 -1 25 -2 'X'; Letter 470 330 -1 60 -42 'Y'
Letter 930 330 1 25 -2 'A'; Letter 930 330 1 60 -42 'B'

$pen = New-Object Drawing.Pen($line, 2)
function Label([double]$x, [double]$y, [bool]$right, [string]$name, $acts, [double]$tx, [double]$ty) {
  $sfL = New-Object Drawing.StringFormat; if ($right) { $sfL.Alignment = 'Far' }
  $g.DrawString($name, $fName, $bInk, (New-Object Drawing.RectangleF(($(if ($right) { $x - 330 } else { $x })), $y, 330, 30)), $sfL)
  $yy = $y + 28; foreach ($a in $acts) { $g.DrawString($a, $fAct, $bQuiet, (New-Object Drawing.RectangleF(($(if ($right) { $x - 330 } else { $x })), $yy, 330, 26)), $sfL); $yy += 24 }
  $sx = if ($right) { $x - 340 } else { $x + 300 }
  $g.DrawLine($pen, $sx, ($y + 15), $tx, $ty)
  $g.FillEllipse((New-Object Drawing.SolidBrush $accent), ($tx - 5), ($ty - 5), 10, 10)
}
# left hand (local x mirrored): labels in the order of their parts from top to bottom, lines end at the edge of each button
Label 40 90 $false (L 'Linker Stick' 'Left stick') @((L 'Laufen' 'Walk'), (L 'Klick im Mech: Elektroschock' 'Click in the Rig: taser'), (L 'gedrückt halten: Kombinationen' 'hold down: combinations')) (470 + 55) (330 - 80)
Label 40 215 $false 'Y' @((L 'Waffe wechseln' 'Switch weapon')) (470 - 60 - 24) (330 - 42)
Label 40 290 $false 'X' @((L 'Nachladen' 'Reload')) (470 - 25 - 24) (330 - 2)
Label 40 360 $false (L 'Menütaste' 'Menu button') @((L 'kurz: Pause' 'short: pause'), (L 'lang: Karte' 'long: map')) (470 - 1) (330 + 36)
Label 40 455 $false (L 'Linker Trigger' 'Left trigger') @((L 'Zielfernrohr (2-fach)' 'Scope (2x)'), (L 'im Mech: linker Arm' 'in the Rig: left arm')) (470 + 140) (330 + 110)
Label 40 560 $false (L 'Linker Griff' 'Left grip') @((L 'Greifhaken' 'Grappling hook'), (L 'im Mech: Winde / Greifarm' 'in the Rig: winch / claw')) (470 + 68) (330 + 193)
# right hand
Label 1360 90 $true (L 'Rechter Stick' 'Right stick') @((L 'Drehen' 'Turn'), (L 'Klick: Nahkampf' 'Click: melee')) (930 - 55) (330 - 80)
Label 1360 190 $true 'B' @((L 'Benutzen, Aufheben' 'Use, pick up'), (L 'Mech ein- und aussteigen' 'Enter and leave the Rig')) (930 + 60 + 24) (330 - 42)
Label 1360 290 $true 'A' @((L 'Springen, Ausweichen' 'Jump, dodge'), (L 'Sprinten, Schnelldruck' 'Sprint, quick-time press')) (930 + 25 + 24) (330 - 2)
Label 1360 390 $true (L 'Rechter Trigger' 'Right trigger') @((L 'Schießen' 'Shoot'), (L 'Leinwand: Klick' 'Floating screen: click'), (L 'im Mech: rechter Arm' 'in the Rig: right arm')) (930 - 140) (330 + 110)
Label 1360 520 $true (L 'Rechter Griff' 'Right grip') @((L 'Granate werfen' 'Throw grenade'), (L 'im Mech: Schild blocken' 'in the Rig: shield block')) (930 - 68) (330 + 193)
$sfc = New-Object Drawing.StringFormat; $sfc.Alignment = 'Center'
$g.DrawString((L 'Linke Hand' 'Left hand'), $fName, $bInk, (New-Object Drawing.RectangleF(320, 740, 300, 30)), $sfc)
$g.DrawString((L 'Rechte Hand' 'Right hand'), $fName, $bInk, (New-Object Drawing.RectangleF(780, 740, 300, 30)), $sfc)
$g.DrawString((L 'Die Waffe folgt dem rechten Controller, die linke Hand greift sie ab etwa 10 cm. Linkshänder: im Installer umschaltbar.' 'The weapon follows the right controller, the left hand grabs it from about 10 cm. Left-handed: switch in the installer.'), $fAct, $bQuiet, (New-Object Drawing.RectangleF(40, 772, 1320, 28)), $sfc)

# combinations
$box = New-Object Drawing.Drawing2D.GraphicsPath; $r = 16; $bx = 40; $by = 812; $bw = 1320; $bh = 160
$box.AddArc($bx, $by, $r * 2, $r * 2, 180, 90); $box.AddArc($bx + $bw - $r * 2, $by, $r * 2, $r * 2, 270, 90); $box.AddArc($bx + $bw - $r * 2, $by + $bh - $r * 2, $r * 2, $r * 2, 0, 90); $box.AddArc($bx, $by + $bh - $r * 2, $r * 2, $r * 2, 90, 90); $box.CloseFigure()
$g.FillPath((New-Object Drawing.SolidBrush (C 238 242 248)), $box); $g.DrawPath((New-Object Drawing.Pen($line, 2)), $box)
$g.DrawString((L 'Kombinationen: linken Stick gedrückt halten, dann …' 'Combinations: hold the left stick down, then …'), $fName, $bInk, 64, 826)
$c1 = @((L 'rechter Stick hoch: Nav-Marker setzen' 'right stick up: set nav marker'), (L 'rechter Stick runter: Musik abspielen' 'right stick down: play music'), (L 'rechter Stick links / rechts: Musik zurück / vor' 'right stick left / right: previous / next track'))
$c2 = @((L 'X: Munitionsart wechseln' 'X: switch ammo type'), (L 'Y: Pistole' 'Y: pistol'), (L 'Menütaste: Karte' 'Menu button: map'))
for ($i = 0; $i -lt 3; $i++) { $g.DrawString($c1[$i], $fAct, $bInk, 64, (862 + $i * 26)); $g.DrawString($c2[$i], $fAct, $bInk, 760, (862 + $i * 26)) }
$g.DrawString((L 'Beide Sticks klicken: Sicht neu zentrieren  ·  3 Sekunden halten: Leinwand ein / aus' 'Click both sticks: recenter view  ·  hold 3 seconds: floating screen on / off'), $fAct, $bQuiet, 64, 942)

$g.Dispose(); $bmp.Save($Out, [Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose(); "saved $Out"
