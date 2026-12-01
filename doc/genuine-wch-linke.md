# Genuine WCH-LinkE observations

Captured 2026-12-01 from a genuine WCH-LinkE (firmware v2.18, serial
0AB38F068F86) on macOS, before it was reflashed. Reference for keeping this
firmware compatible.

## DAP mode (1a86:8012)

```
bcdUSB=0200 class=ef/02/01 mps0=64 bcdDevice=0218  speed=full (12 Mbps)
manufacturer='wch.cn' product='WCH-Link'
config 1 attrs=80 maxpower=500mA
  intf 0 class=ff/00/00 str='WCH CMSIS-DAP'
    ep 02 bulk mps=64      (DAP OUT)
    ep 83 bulk mps=64      (DAP IN)
  intf 1 class=0a/00/00    (CDC data)
    ep 03 bulk mps=64
    ep 81 bulk mps=64
  intf 2 class=02/02/01    (CDC comm)
    ep 84 intr mps=64 interval=1
no BOS descriptor
```

Note: DAP IN is 0x83 (not 0x81), and the CDC data interface comes before the
comm interface.

## RV mode (1a86:8010)

```
bcdUSB=0110 class=ef/02/01 mps0=64 bcdDevice=0218  speed=full (12 Mbps)
manufacturer='wch.cn' product='WCH-Link'
config 1 attrs=80 maxpower=100mA
  intf 0 class=ff/80/55
    ep 82 bulk mps=64      (data IN)
    ep 02 bulk mps=64      (data OUT)
    ep 81 bulk mps=64      (command IN)
    ep 01 bulk mps=64      (command OUT)
  intf 1 class=02/02/01
    ep 84 intr mps=64 interval=1
  intf 2 class=0a/00/00
    ep 83 bulk mps=64
    ep 03 bulk mps=64
no BOS descriptor
```

## Protocol traces (wlink, RV mode)

```
810d01 01      -> 820d04 02121200      GetProbeInfo: v2.18, variant 0x12 (LinkE)
810c02 0101    -> 820c01 01            SetSpeed(riscvchip=1, High)
810c02 8b01    -> 820c01 01            SetSpeed(riscvchip=0x8b CH570, High)
810d01 02      -> 815501 01            AttachChip failed (error frame)
```

AttachChip to the CH572 board failed with every family code (CH570, CH57X,
CH582, CH59X, CH585) and with
`--speed low`, also after enabling the 3.3 V output.

## SetIAPMode (81 0f 01 01)

The genuine firmware does not answer; it re-enumerates as 4348:55e0
(bcdUSB 0110, bcdDevice 0100, no strings, one interface with bulk EP
82/02/81/01, 64 bytes). This is **not** the ROM ISP that wchisp speaks:
wchisp's identify (`a1 12 00 ...`) and the EVT IAP sample's commands
(0x80..0x84) are all answered with `fe 00`. It appears to be WCH's own IAP
program in user flash, used by WCH-LinkUtility for firmware updates.
