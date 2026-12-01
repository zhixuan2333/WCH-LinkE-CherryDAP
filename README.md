# ch32v305_dap
Alternate firmware for the WCH-LinkE - enable ARM DAP debugging in USB-2.0 High Speed mode.

Supports SWD clock speed up to 10MHz - flash speed of >100kB/s. 

See https://oshwhub.com/fanhuacloud/wch-linke/ for details and instructions (machine-translated: https://oshwhub-com.translate.goog/fanhuacloud/wch-linke?_x_tr_sl=auto&_x_tr_tl=en&_x_tr_hl=en&_x_tr_pto=wapp)

Binaries included. Flash them to a WCH-LinkE probe: push the 'IAP' button and then plug in the probe. Then flash it using the [wchisp](https://github.com/ch32-rs/wchisp) tool, or [wlink](https://github.com/ch32-rs/wlink).

Forked from https://gitee.com/fhcloud/ch32v305_dap/

# Modes

One image, two USB personalities, selected at boot. The mode is stored in the
last 4 KB flash page and survives resets and power cycles.

| Mode | VID:PID | Used by |
|------|---------|---------|
| DAP  | 1a86:8012 | CMSIS-DAP v2 (USB HS) for ARM SWD/JTAG + VCOM: probe-rs, OpenOCD, pyOCD |
| RV   | 1a86:8010 | WCH-Link protocol for WCH RISC-V parts (RVSWD 2-wire, SDI 1-wire): wlink, probe-rs, minichlink |

Fresh flash starts in DAP mode. Switch with wlink:

```bash
wlink mode-switch --rv    # DAP -> RV
wlink mode-switch --dap   # RV  -> DAP
```

RV-mode status: probe info, attach/chip detection, raw DMI, ESIG, reset and
mode switching are implemented; wlink's built-in flash commands are not yet
(probe-rs flashes through DMI and does not need them). See
`doc/genuine-wch-linke.md` for the genuine probe's descriptors and traces.

Flashing this firmware: hold the IAP button while plugging in (ROM ISP), then
`wchisp flash build-Release/CH32V305_DAP.bin`.

# Build

Clone with submodules (CherryUSB v1.6.1, CherryRB):

```bash
git clone --recursive <this repo>
# or, in an existing clone
git submodule update --init
```

Either the MounRiver (WCH) GCC or upstream xPack `riscv-none-elf-gcc` works.
Interrupt handlers use the standard `interrupt("machine")` attribute (see
`User/irq.h`); the WCH-only `WCH-Interrupt-fast` attribute is silently ignored
by upstream GCC and produces handlers that return with `ret` instead of `mret`.

```bash
./build.sh            # Release (-O3 + LTO), output in build-Release/
./build.sh MinSizeRel # -Os
```

The original instructions using the MRS toolchain:

1. Install [MRS Toolchain](https://github.com/ch32-riscv-ug/MounRiver_Studio_Community_miror) from mirror.
```bash
curl -OL "https://github.com/ch32-riscv-ug/MounRiver_Studio_Community_miror/releases/download/1.92-toolchain/MRS_Toolchain_Linux_x64_V1.92.tar.xz"
tar -xf MRS_Toolchain_Linux_x64_V1.92.tar.xz
sudo cp -r "MRS_Toolchain_Linux_x64_V1.92/RISC-V_Embedded_GCC12" "/opt/riscv/"
rm MRS_Toolchain_Linux_x64_V1.92.tar.xz
rm -r MRS_Toolchain_Linux_x64_V1.92
export PATH=/opt/riscv/bin:$PATH
```

2. Run cmake as following commands
```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

3. Binaries are created in build directory.
