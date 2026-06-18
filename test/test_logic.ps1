# Native-equivalent test of the autoterm component logic against REAL log frames.
# Mirrors crc16_(), send_frame_() and handle_status_() from autoterm.cpp exactly.

$script:fail = 0
function Check($name, $got, $exp) {
  if ("$got" -eq "$exp") { "  [PASS] {0,-34} = {1}" -f $name, $got }
  else { $script:fail++; "  [FAIL] {0,-34} got={1} exp={2}" -f $name, $got, $exp }
}

function Crc16([byte[]]$d) {
  $crc = 0xFFFF
  foreach ($b in $d) {
    $crc = $crc -bxor $b
    for ($i=0; $i -lt 8; $i++) {
      if ($crc -band 1) { $crc = ($crc -shr 1) -bxor 0xA001 } else { $crc = $crc -shr 1 }
    }
  }
  return $crc
}
# parse "AA,4,.." -> byte[]
function ToBytes($s) { $s.Split(",") | ForEach-Object { [byte][Convert]::ToInt32($_,16) } }

# send_frame_(cmd,payload): AA 03 LEN 00 CMD payload CRC_HI CRC_LO
function BuildFrame([byte]$cmd, [byte[]]$payload) {
  $f = [System.Collections.Generic.List[byte]]::new()
  $f.Add(0xAA); $f.Add(0x03); $f.Add([byte]$payload.Count); $f.Add(0x00); $f.Add($cmd)
  foreach ($b in $payload) { $f.Add($b) }
  $crc = Crc16 $f.ToArray()
  $f.Add([byte](($crc -shr 8) -band 0xFF))   # HI first
  $f.Add([byte]($crc -band 0xFF))             # LO second
  return (($f | ForEach-Object { $_.ToString('X').ToUpper() }) -join ",")
}

function StateStr([int]$p0) {
  switch ($p0) { 0 {"Standby"} 1 {"Ignition"} 2 {"Heating"} 3 {"Shutdown / Ventilation"} 4 {"Cooldown"} default {"Unknown"} }
}

# int8: 0..127 stay, 128..255 wrap to negative (matches (int8_t) cast in C++)
function S8([int]$v) { if ($v -gt 127) { $v - 256 } else { $v } }

# Decode a heater 0x0F status frame the way handle_status_() does.
# $model = "air_2d" (default, 19-byte) or "flow_5d" (18-byte, different layout).
function DecodeStatus($frameStr, $model = "air_2d") {
  $b = ToBytes $frameStr
  $flen = 5 + $b[2] + 2
  $calc = Crc16 ($b[0..($flen-3)])
  $crcOk = ((($calc -shr 8) -band 0xFF) -eq $b[$flen-2]) -and (($calc -band 0xFF) -eq $b[$flen-1])
  $p = $b[5..($b.Count-1)]   # payload starts after CMD
  if ($model -eq "flow_5d") {
    # 18-byte liquid layout, verified against real captures.
    [pscustomobject]@{
      crcOk   = $crcOk
      state   = StateStr $p[0]
      voltage = [math]::Round((($p[5] -shl 8) -bor $p[6]) * 0.1, 1)
      coolant = S8 $p[4]            # verified = water temp
      t3      = S8 $p[3]
      core    = S8 $p[7]
      glow    = ($p[12] -ne 0)
      running = ($p[0] -ne 0)
    }
  } else {
    # 19-byte air layout.
    [pscustomobject]@{
      crcOk   = $crcOk
      state   = StateStr $p[0]
      voltage = [math]::Round($p[6] * 0.1, 1)
      core    = $p[8]
      fanSet  = $p[11]
      fanAct  = $p[12]
      fuelHz  = [math]::Round($p[14] * 0.01, 2)
      intake  = S8 $p[3]
      external = S8 $p[4]
      running = ($p[0] -eq 1 -or $p[0] -eq 2)
    }
  }
}

# Build a heater->panel status frame (SRC 0x04, cmd 0x0F) with valid CRC.
function BuildStatusFrame([byte[]]$payload) {
  $f = [System.Collections.Generic.List[byte]]::new()
  $f.Add(0xAA); $f.Add(0x04); $f.Add([byte]$payload.Count); $f.Add(0x00); $f.Add(0x0F)
  foreach ($b in $payload) { $f.Add($b) }
  $crc = Crc16 $f.ToArray()
  $f.Add([byte](($crc -shr 8) -band 0xFF))
  $f.Add([byte]($crc -band 0xFF))
  return (($f | ForEach-Object { $_.ToString('X').ToUpper() }) -join ",")
}

"=== RX: decode real heater status frames (0x0F) ==="
"`n-- Standby (settings.txt) --"
$d = DecodeStatus "AA,4,13,0,F,0,1,0,12,7F,0,83,1,25,0,0,0,0,0,0,0,0,0,60,73,81"
Check "crc valid"   $d.crcOk   "True"
Check "state"       $d.state   "Standby"
Check "voltage (V)" $d.voltage "13.1"
Check "core (C)"    $d.core    "37"
Check "running"     $d.running "False"

"`n-- Heating full power (heizen bis warm.txt) --"
$d = DecodeStatus "AA,4,13,0,F,2,4,0,A,7F,0,80,1,92,1,0,46,46,0,96,0,96,0,60,53,F1"
Check "crc valid"   $d.crcOk   "True"
Check "state"       $d.state   "Heating"
Check "voltage (V)" $d.voltage "12.8"
Check "core (C)"    $d.core    "146"
Check "fan set/act" "$($d.fanSet)/$($d.fanAct)" "70/70"
Check "fuel (Hz)"   $d.fuelHz  "1.5"
Check "running"     $d.running "True"

"`n-- Cooldown (cooling down.txt) --"
$d = DecodeStatus "AA,4,13,0,F,4,0,0,D,7F,0,74,1,A2,5,0,46,47,0,0,0,0,35,60,D9,25"
Check "crc valid"   $d.crcOk   "True"
Check "state"       $d.state   "Cooldown"
Check "core (C)"    $d.core    "162"
Check "fuel off"    $d.fuelHz  "0"

"`n-- Ventilation (lüfter auf 70 pro.txt) --"
$d = DecodeStatus "AA,4,13,0,F,3,23,0,F,7F,0,82,1,22,8,0,41,42,0,0,0,0,0,60,FB,98"
Check "crc valid"   $d.crcOk   "True"
Check "state"       $d.state   "Shutdown / Ventilation"
Check "fan set/act" "$($d.fanSet)/$($d.fanAct)" "65/66"

"`n-- 2D byte3/4 = intake / external air (real heating frame) --"
$d = DecodeStatus "AA,4,13,0,F,2,4,0,A,7F,0,80,1,92,1,0,46,46,0,96,0,96,0,60,53,F1" "air_2d"
Check "intake (C)"   $d.intake   "10"
Check "external n/c" $d.external  "127"

"`n=== RX (5D): REAL Flow 5D captures @2400 baud (model=flow_5d) ==="
"`n-- 5D standby (Startup_new.txt) - water 27C confirmed --"
$d = DecodeStatus "AA,04,12,00,0F,00,01,00,1C,1B,00,7A,1A,00,00,01,2A,00,00,00,00,00,00,3D,55" "flow_5d"
Check "crc valid"     $d.crcOk    "True"
Check "state"         $d.state    "Standby"
Check "voltage (V)"   $d.voltage  "12.2"
Check "coolant=27C"   $d.coolant  "27"
Check "glow off"      $d.glow     "False"
Check "running"       $d.running  "False"

"`n-- 5D preheat/ignition (heater start_new.txt) --"
$d = DecodeStatus "AA,04,12,00,0F,02,01,00,1C,1B,00,77,1A,00,00,01,2A,FF,00,00,00,00,00,59,0D" "flow_5d"
Check "crc valid"     $d.crcOk    "True"
Check "voltage drop"  $d.voltage  "11.9"
Check "coolant=27C"   $d.coolant  "27"
Check "glow ON"       $d.glow     "True"
Check "running"       $d.running  "True"

"`n=== TX: my send methods must reproduce REAL panel frames byte-for-byte ==="
# request_status() -> 0x0F ; real display frame: AA,3,0,0,F,58,7C
Check "request_status()"            (BuildFrame 0x0F @())                        "AA,3,0,0,F,58,7C"
# stop_heater() -> 0x03 ; real: AA,3,0,0,3,5D,7C
Check "stop_heater()"               (BuildFrame 0x03 @())                        "AA,3,0,0,3,5D,7C"
# settings poll 0x02 len0 ; real: AA,3,0,0,2,9D,BD
Check "request settings (0x02)"     (BuildFrame 0x02 @())                        "AA,3,0,0,2,9D,BD"
# start_heater(mode=4,temp=0xF,power=5) ; real: AA,3,6,0,1,FF,FF,4,F,0,5,7A,1F
Check "start_heater(4,15,5)"        (BuildFrame 0x01 @(0xFF,0xFF,0x04,0x0F,0x00,0x05)) "AA,3,6,0,1,FF,FF,4,F,0,5,7A,1F"
# set_target_temperature(30=0x1E) ; real: AA,3,6,0,2,FF,FF,2,1E,0,5,F7,7C
Check "set_target_temperature(30)"  (BuildFrame 0x02 @(0xFF,0xFF,0x02,0x1E,0x00,0x05)) "AA,3,6,0,2,FF,FF,2,1E,0,5,F7,7C"
# ventilate(6) ; real: AA,3,4,0,23,FF,FF,6,F,C5,F
Check "ventilate(6)"                (BuildFrame 0x23 @(0xFF,0xFF,0x06,0x0F))      "AA,3,4,0,23,FF,FF,6,F,C5,F"
# report_panel_temperature(0x12) ; real: AA,3,1,0,11,12,B0,D1
Check "report_panel_temperature(18)" (BuildFrame 0x11 @(0x12))                   "AA,3,1,0,11,12,B0,D1"

"`n==============================================="
if ($script:fail -eq 0) { "RESULT: ALL TESTS PASSED" } else { "RESULT: $script:fail TEST(S) FAILED" }