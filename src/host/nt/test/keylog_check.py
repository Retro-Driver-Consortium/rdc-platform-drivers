"""Guard against accidentally logging key data in shipped sources.

Check plausible diagnostics that name report or key bytes directly or use
ordinary wrappers and macros, including do/while macros. Check byte writes
to debug and serial ports as well. This is not a proof against evasion.
"""
import argparse
import os
import re
from pathlib import Path


STRING = r'"(?:\\.|[^"\\])*"'
QUOTED = STRING + r"|'(?:\\.|[^'\\])*'"
COMMENTS = re.compile(r"(" + QUOTED + r")|/\*.*?\*/|//[^\n]*", re.S)
ASM_COMMENTS = re.compile(r"(" + QUOTED + r")|;[^\n]*")
STRINGS = re.compile(STRING)
STRING_LITERAL = re.compile(r"(?:\s*" + STRING + r")+\s*")
TOKENS = re.compile(QUOTED + r"|[][(){},]")
WORD = re.compile(r"[A-Za-z_]\w*")
NORMAL = re.compile(QUOTED + r"|\S")
MACRO = re.compile(r"(?m)^[ \t]*#[ \t]*define[ \t]+(\w+)(?:\(([^)\n]*)\))?[ \t]+([^\n]+)")
ASM_CONSTANT = re.compile(r"(?im)^\s*(?:%define\s+(\w+)|(\w+)\s+equ)\s+(\w+)\s*$")
CALL = re.compile(r"\b([A-Za-z_]\w*)[ \t\n]*(?=\()")
ASM_CALL = re.compile(r"(?im)\b(?:call|invoke|ccall)\s+(\w+)\b([^\n]*)")
ASM_LABEL = re.compile(r"(?m)^[ \t]*([A-Za-z_]\w*):")
ASM_PORT = re.compile(r"(?im)\b(out|in)\s+([^,\n]+),\s*([^,\s]+)|"
                      r"\b(mov|inc|dec)\s+(dx|edx|dl|dh)\b(?:[ \t]*,\s*([^\s,]+))?")
FUNCTION = re.compile(r"\b([A-Za-z_]\w*)\s*\(([^();{}]*)\)\s*(?=\{)")
ASSIGNMENT = re.compile(r"\b([A-Za-z_]\w*)\s*(?:([-+*/%&|^]?=)(?!=)\s*|(\+\+|--))|"
                        r"(\+\+|--)\s*([A-Za-z_]\w*)")
ASSIGNMENT_END = re.compile(QUOTED + r"|[][(){},;]")
LENGTH_NAME = re.compile(r"(?i:(?:\w*_)?(?:len|length))|\w+(?:Len|Length)")
LENGTH_FIELD = re.compile(r"(?:[A-Za-z_]\w*(?:->|\.))+(?:Len|Length)\b", re.I)
DECLARATION = re.compile(r"[ \t]*(?:[A-Za-z_]\w*[ \t*]+)+\Z")
LITERAL = re.compile(r"(?:" + QUOTED + r"|[+-]?(?:0[xX][0-9a-fA-F]+|\d+)[uUlL]*|"
                     r"TRUE|FALSE|NULL)")
KEY_TEXT = re.compile(r"\b(?:(?:kbd|keyboard) report|typematic|(?:scan|key|make)[ _-]*code|modifiers?)\b", re.I)
KEY_STATE_TEXT = re.compile(
    r"\b(?:shift|ctrl|control|alt|(?:caps|num|scroll)[ -]+lock|key[ -]+(?:down|up|press)|make|break)\b", re.I)
CONVERSION = re.compile(r"%[-+#0 ']*(?:\d+|\*)?(?:\.(?:\d+|\*))?(?:hh|ll|I32|I64|[hljztLI])?[a-zA-Z]")
LENGTH_EVENT = re.compile(r"(?:kbd|keyboard) report of %(?:l)?u bytes"
                          r"(?: at %(?:l)?u ms)?(?:\\n)?\Z", re.I)
TIME_EVENT = re.compile(r"typematic at %(?:l)?u ms(?:\\n)?\Z", re.I)

STRICT_PATH = re.compile(r"hid|kbd|key|ps2|input|i8042|smbtp|ptp", re.I)
STRICT_CONTENT = re.compile(
    r"\b(?:KbdReport|OsKbdInput|HidKbdToBoot|UKEY_\w*|KEYBOARD_INPUT_DATA|USB_KEY_EVENT)\b")
LEGACY_KEY = re.compile(
    r"\b(?:\w*(?:kbd|keyq|keyboard|scancode|keycode|keybyte|scanbyte)\w*|key_data|key_byte|scan_code|scan_byte|scan|"
    r"plat_key|kq_\w*)\b", re.I)
PORT_READERS = {"inb", "inp", "_inp", "read_port_uchar", "read_port_ushort", "read_port_ulong",
                "osin8", "osin16", "osin32", "__inbyte"}
PORT_WRITERS = {"outb", "outw", "outl", "outp", "_outp", "outpw", "_outpw",
                "write_port_uchar", "write_port_ushort", "write_port_ulong", "__outbyte", "__outword", "__outdword",
                "osout8", "osout16", "osout32"}
DEBUG_PORTS = {0xE9, 0x3F8, 0x2F8, 0x3E8, 0x2E8}
SERIAL_NAMES = {"debugport", "com_port", "com"}
BUFFER_FORMATS = {"sprintf", "vsprintf", "snprintf", "vsnprintf", "ksnprintf", "sprintf_s", "vsprintf_s"}
RAW = {"oslogstr", "puts", "fputs", "putchar", "fputc", "outputdebugstringa", "outputdebugstringw",
       "outputdebugstring", "printz", "hex32"}
FORMATS = {
    "usblog": 1, "usbformat": 2, "usbvformat": 2, "dbgprintex": 2, "kdprintex": 2,
    "sprintf": 1, "vsprintf": 1, "fprintf": 1, "vfprintf": 1,
    "snprintf": 2, "vsnprintf": 2, "ksnprintf": 2,
    "sprintf_s": 2, "vsprintf_s": 2, "fprintf_s": 1, "vfprintf_s": 1,
}
PRINT = re.compile(r"(?:\w*printf(?:_s)?|dbg\d*|dbgprint|kdprint|rl_log|rllog|hid_log|warn|refuse|print)\Z")

SAFE_NAMES = {"vid", "pid", "Vid", "Pid", "h->Name",
              "Interface", "InterfaceNumber", "IfNum", "st", "Status"}
CLOCKS = {"OsTimeMs()", "now", "Now"}
I2C_REPORT = "fixture/input/i2chid_fixture.c"

# AUX routing has already classified input before these pad drivers receive it.
# Their identification code reads pad IDs and capabilities through that interface.
PTR_ONLY = {
    "src/input/ps2tp/ps2tp.c": "Pad IDs and capabilities come from AUX command replies.",
}

# Each key is a source path and the call text with whitespace outside literals removed.
EXEMPTIONS = {
    ("src/host/9x/dos/platdos.c",
     r'kprintf("dos: PS/2 touchpad %s\n",ps2tp_name())'):
        "Name from AUX touch pad identification.",
    ("src/host/9x/dos/platdos.c",
     r'kprintf("dos: TSC %lu kHz\n",tsc_per_ms)'):
        "Measured processor clock frequency.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: message %s vm=%08lx\n",name,vm)'):
        "Fixed VMM control message name and VM handle.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"i2c: THC %04x has no ACPI device of its own, left alone\n",c->Device)'):
        "PCI device ID of the controller.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"i2c: THC %04x: no usable _DSM, ICRS or ISUB, left alone\n",c->Device)'):
        "PCI device ID of the controller.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"i2c: THC %04x: the firmware has a device reset that is not used\n",c->Device)'):
        "PCI device ID of the controller.",
    ("src/i2c/i2chidnt/thc.c",
     r'UsbLog(LOG_ERR,"i2c: THC %04x did not stop, off until Windows starts again\n",t->Device)'):
        "PCI device ID of the controller.",
    ("src/i2c/i2chidnt/thc.c",
     r'UsbLog(LOG_INFO,"i2c: THC %04x started, device at %02x\n",t->Device,t->Fw.Address)'):
        "PCI device ID of the controller and the I2C address of its device.",
    ("src/i2c/i2chidnt/thc.c",
     r'UsbLog(LOG_ERR,"i2c: THC %04x not started: %s\n",t->Device,step)'):
        "PCI device ID of the controller and a fixed name of the step that failed.",
    ("src/i2c/i2chidnt/thc.c",
     r'UsbLog(LOG_INFO,"i2c: THC %04x: status %08x, cause %08x, started again\n",t->Device,Read(t,INT_STATUS),Read(t,ERR_CAUSE))'):
        "PCI device ID of the controller and its two error registers.",
    ("src/i2c/i2chidnt/thc.c",
     r'UsbLog(LOG_INFO,"i2c: THC %04x: no answer to the reset\n",t->Device)'):
        "PCI device ID of the controller.",
    ("src/i2c/i2chidnt/thc.c",
     r'UsbLog(LOG_ERR,"i2c: THC %04x: the device does not finish its reset, off until the next wake\n",t->Device)'):
        "PCI device ID of the controller.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbFormat(name,sizeof(name),"I2cOwned%u",i)'):
        "Index of the registry setting for the controller's owned range.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbFormat(c->Name,sizeof(c->Name),"%s",What)'):
        "Controller name supplied when mapping its registers.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"i2c %02x:%02x.%u: %04x:%04x is not a DesignWare I2C controller (%08x)\n",'
     r'Bus,Dev,Fn,vid,did,MmioRd32(regs+DW_COMP_TYPE))'):
        "PCI address, vendor and device IDs, and the component type register.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbFormat(c->Name,sizeof(c->Name),"%02x:%02x.%u",Bus,Dev,Fn)'):
        "PCI address used as the controller name.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"acpi: %s: namespace path too long, skipped\n",src)'):
        "Firmware namespace path that exceeded the size limit.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbFormat(c->CtrlPath,sizeof(c->CtrlPath),"%s",Path)'):
        "Firmware namespace path identifying the controller.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbFormat(c->Hid,sizeof(c->Hid),"%s",Hid)'):
        "ACPI hardware ID identifying the controller.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"acpi: %s: invalid resource source path, skipped\n",d.Name)'):
        "ACPI device name for an invalid resource source path.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_DBG,"acpi: %s: not in the namespace, skipped\n",d.Name)'):
        "ACPI device name of a device the namespace does not have.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_DBG,"acpi: %s: no usable controller scope, skipped\n",d.Name)'):
        "ACPI device name for a missing controller scope.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"acpi: %s (%s) HID over I2C at %02x on %s, %u kHz%s\n",'
     r'd.Name,hid,addr,ctrl[0]?ctrl:"?",speed/1000,tmp.NRegs?"":", descriptor register unknown")'):
        "ACPI device and controller identity, I2C address, bus speed in kHz and descriptor register availability.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_DBG,"acpi: %s (%s) HID over I2C, address set at run time\n",d.Name,hid)'):
        "ACPI device name and hardware ID for a run-time address.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"acpi: %s: no usable namespace path, skipping HID candidates\n",d.Name)'):
        "ACPI device name for an unusable namespace path.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbFormat(c->Name,sizeof(c->Name),"%s %s",name,DwHids[k].Hid)'):
        "ACPI device name and hardware ID used to name the controller.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"acpi: %s: _STA not readable, controller left alone\n",path)'):
        "Firmware namespace path of a controller whose _STA gave no result.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"acpi: %s: no usable address from _CRS, controller left alone\n",path)'):
        "Firmware namespace path of a controller without a usable address.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"acpi: %s: %08x is memory, controller left alone\n",path,base)'):
        "Firmware namespace path and the physical address _CRS gave.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"acpi: PCI %02x:%02x.%u: no unique namespace route, skipping HID candidates\n",'
     r'c->Bus,c->Dev,c->Fn)'):
        "Controller PCI address for an ambiguous namespace route.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbFormat(c->Name,sizeof(c->Name),"AMD FCH I2C%u",i<5?i:5)'):
        "Fixed controller name and index.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_DBG,"aml: %s.%s ran\n",path,method)'):
        "ACPI namespace path and method name after a successful evaluation.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"aml: %s.%s not run\n",path,method)'):
        "ACPI namespace path and method name of a method the interpreter refused.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"i2c: %s has data without its interrupt line, polling without GPIO\n",'
     r't->Candidate->Path)'):
        "ACPI device path of a HID whose GPIO line does not follow its data.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"aml: %s (%s) _STA=%x: absent, skipped\n",path,hid[0]?hid:cid,(ULONG)s)'):
        "ACPI device path, hardware or compatible ID, and _STA device status.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"aml: %s (%s) at %02x on %s, descriptor register %04x (_DSM)\n",'
     r'path,cd->Hid[0]?cd->Hid:"?",cd->Addr,cd->Ctrl[0]?cd->Ctrl:"?",reg)'):
        "ACPI device and controller identity, I2C address and descriptor register address.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"aml: %s (%s) at %02x on %s, descriptor register from _DSM unknown\n",'
     r'path,cd->Hid[0]?cd->Hid:"?",cd->Addr,cd->Ctrl[0]?cd->Ctrl:"?")'):
        "ACPI device and controller identity and I2C address.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"aml: %s at %02x on %s, protocol node of family %u\n",'
     r'path,cd->Addr,cd->Ctrl[0]?cd->Ctrl:"?",family)'):
        "ACPI device path, I2C address, controller name and protocol family number.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_DBG,"acpi: HID at %02x: resource source %s is not an owned controller, skipped\n",'
     r'cd->Addr,cd->CtrlPath)'):
        "I2C address and ACPI path of the unowned controller.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"i2c: DesignWare I2C controller %s%s%s at %08x, FIFO %u/%u, %u MHz%s\n",'
     r'c->Name,c->AcpiName[0]?" = ":"",c->AcpiName,c->Phys,c->TxDepth,c->RxDepth,c->ClkMhz,'
     r'c->BiosFast?", fast mode set by the firmware":"")'):
        "Controller identity, register base, FIFO depths, clock rate and firmware speed flag.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"i2c: %s uses GpioInt %s/%u (%s) for data ready\n",'
     r'cd->Path,cd->IntCtrl,cd->IntPin,cd->IntActiveLow?"active low":"active high")'):
        "ACPI device path and GPIO interrupt controller, pin and polarity.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"i2c: %s uses reset line %s/%u\n",cd->Path,cd->RstCtrl,cd->RstPin)'):
        "ACPI device path and GPIO reset controller and pin.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbFormat(Info->Name,sizeof(Info->Name),"%s",c->AcpiName[0]?c->AcpiName:c->Name)'):
        "Controller name from ACPI or controller enumeration.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"i2c: %s unavailable at wake, will retry\n",c->Name)'):
        "Controller name and fixed wake retry message.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_INFO,"i2c: %s recovered after wake\n",c->Name)'):
        "Controller name and fixed wake recovery message.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbLog(LOG_ERR,"i2c: %s wake retries exhausted\n",c->Name)'):
        "Controller name and fixed wake failure message.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbFormat(Buf,Size,"I2CCTRL %d %s acpi=%s phys=%08x fifo=%u/%u clk=%u",'
     r'Index,c->Name,c->AcpiName[0]?c->AcpiName:"-",c->Phys,c->TxDepth,c->RxDepth,c->ClkMhz)'):
        "Controller index, names, register base, FIFO depths and clock rate.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbFormat(Name,NameSize,"I2C controller %02x:%02x.%u",c->Bus,c->Dev,c->Fn)'):
        "Controller PCI address used in the displayed name.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbFormat(Detail,DetailSize,"DesignWare I2C, PCI %04X:%04X%s%s\nRegisters at %08X, FIFO %u/%u, "'
     r'"clock %u MHz",c->Vendor,c->Device,c->AcpiName[0]?", ACPI ":"",c->AcpiName,'
     r'c->Phys,c->TxDepth,c->RxDepth,c->ClkMhz)'):
        "PCI vendor and device IDs, ACPI name, register base, FIFO depths and clock rate.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbFormat(Name,NameSize,"I2C controller %s",c->Name)'):
        "Controller name used in the displayed name.",
    ("src/i2c/i2chidnt/i2cctrl.c",
     r'UsbFormat(Detail,DetailSize,"DesignWare I2C (ACPI / fixed address)\nRegisters at %08X, FIFO %u/%u, "'
     r'"clock %u MHz",c->Phys,c->TxDepth,c->RxDepth,c->ClkMhz)'):
        "Controller register base, FIFO depths and clock rate.",
    # IsrHook is installed only via IOCTL_INTERNAL_I8042_HOOK_MOUSE. Its history
    # starts after i8042prt routes the AUX byte to the mouse hook. In AuxRead,
    # the separate polled path returns a port byte only after checking the AUX bit.
    ("src/input/ps2tp/ps2.c",
     r'kprintf("ps2: pointing device BIOS call %04lx answered by WINUSB\n",c->eax&0xFFFF)'):
        "Pointing device BIOS function number from the call registers.",
    ("src/input/ps2tp/ps2.c",
     r'kprintf("ps2: IRQ %d lost, the PS/2 mouse is left to Windows\n",ps2_irqno)'):
        "Mouse IRQ number.",
    ("src/input/ps2tp/ps2.c",
     r'kprintf("ps2: IRQ %d is not shareable, the PS/2 mouse is left to Windows\n",irq)'):
        "Mouse IRQ number.",
    ("src/input/ps2tp/ps2.c",
     r'kprintf(id<0?"ps2: no PS/2 mouse\n":"ps2: cannot enable auxiliary interrupt\n")'):
        "Fixed strings selected by AUX setup or interrupt enable status.",
    ("src/input/ps2tp/ps2.c",
     r'kprintf("ps2: %s%s on IRQ %d\n",id==6?"touchpad on SMBus, ":id==5?"touchpad ":"",'
     r'id>=5?ps2tp_name():id==4?"IntelliMouse Explorer (wheel, 5 buttons)":id==3?"IntelliMouse (wheel)":stick?"TrackPoint (middle button scrolls)":"standard mouse",'
     r'irq)'):
        "AUX mouse or touch pad identification and its IRQ number.",
    ("src/input/ps2tp/ps2.c",
     r'kprintf("ps2: stop (%lu packets, %lu bad bytes)\n",n_pkts,n_bad)'):
        "Packet and error counts after filtering for AUX status.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: cannot map %08lx\n",phys)'):
        "Physical address requested from the memory mapper.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: IRQ %d cannot be virtualized, polling only\n",irq)'):
        "IRQ number requested from the VMM.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: IRQ %d attached\n",irq)'):
        "IRQ number attached to the VMM.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: mouse client %04lx:%04lx\n",mcb_sel,mcb_off)'):
        "Mouse callback selector and offset.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: %s is present, pointer, I2C and SMBus stay off\n",winmouse==1?"WINMOUSE.DRV as mouse.drv":w'
     r'insys?"WINUSB.SYS":"WINUSB.386/WINUSB.VXD")'):
        "Fixed name of the installed driver that owns the pointing device.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: SYSTEM.INI D600 cf=%lu eax=%lx ecx=%lx\n",read_err,regs.eax,regs.ecx)'):
        "File service status and returned registers for a SYSTEM.INI read.",
    ("src/host/9x/setup/ps2import.h",
     r'sprintf(scratch[acquired],"PLATP%03u.$$$",n)'):
        "Bounded counter used to construct a Setup scratch filename.",
    ("src/host/9x/setup/ps2import.h",
     r'warn("PS/2 scratch file left in SYSTEM: %s",file)'):
        "Generated Setup scratch filename.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: marker version %04x caps %08lx\n",WIN_VERSION,(unsignedlong)PLAT_BUILD_CAPS)'):
        "Build version and per-image capability constants.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: Plug and Play start (options %08lx/%04x)\n",cb->opts,cb->opts2)'):
        "Configured option flags from the shared control block.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: no DOS driver, standalone start (SYSTEM.INI options %08lx/%04x)\n",cb->opts,cb->opts2)'):
        "Configured option flags from SYSTEM.INI.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: first Appy init state %08lx\n",state)'):
        "Deferred initialization state.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: state %lx after %d tries, starting\n",state,*tries)'):
        "Deferred initialization state and retry count.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: V86 entry %08lx\n",cb->vxd_entry)'):
        "Registered V86 entry address.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: device id %04x is taken by %08lx, not loaded\n",PLAT_VXD_ID,ddb)'):
        "VxD identifier and existing device descriptor address.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: VM %08lx %s %08lx\n",vm,msg==0x07?"create":msg==0x08?"critical init":msg==0x09?"init":msg=='
     r'0x0A?"terminate":msg==0x0B?"not executeable":"destroy",edx)'):
        "VM handle, lifecycle event and VMM callback argument.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: loaded at the start of Windows, VMM %lx\n",version)'):
        "VMM version at boot.",
    ("src/host/9x/vxd/platvxd.c",
     r'kprintf("vxd: dynamic load, VMM %lx\n",vmm_version())'):
        "VMM version at dynamic load.",
    ("src/i2c/i2chid/dwi2c.c",
     r'kprintf("i2c: %02x:%02x.%u: registers moved since the start, controller left alone\n",p->bus,p->dev,p->fn)'):
        "PCI address of a controller whose BAR moved.",
    ("src/i2c/i2chid/dwi2c.c",
     r'kprintf("i2c: %02x:%02x.%u: registers above 4 GB, controller left alone\n",p->bus,p->dev,p->fn)'):
        "PCI address of a controller with its BAR above 4 GB.",
    ("src/i2c/i2chid/dwi2c.c",
     r'kprintf("i2c: %02x:%02x.%u: no room to note its registers, controller left alone\n",p->bus,p->dev,p->fn)'):
        "PCI address of a controller whose BAR could not be noted.",
    ("src/i2c/i2chid/dwi2c.c",
     r'DBG("i2c: %08lx: component type %08lx, not a DesignWare I2C\n",phys,rd(c,IC_COMP_TYPE))'):
        "Controller MMIO base and component type register.",
    ("src/i2c/i2chid/dwi2c.c",
     r'DBG("i2c: %s: no usable register address from _CRS\n",path)'):
        "ACPI namespace path of a controller without a usable address.",
    ("src/i2c/i2chid/dwi2c.c",
     r'kprintf("i2c: %s (%08lx): no controller answers\n",path,base)'):
        "ACPI namespace path and MMIO base of a silent controller.",
    ("src/i2c/i2chid/dwi2c.c",
     r'DBG("i2c: %s: no register address in ACPI\n",acpipath)'):
        "ACPI namespace path for a missing register address.",
    ("src/i2c/i2chid/dwi2c.c",
     r'kprintf("i2c: %s (%08lx): controller does not start\n",acpipath,base[0])'):
        "ACPI namespace path and MMIO base of a controller that failed to start.",
    ("src/i2c/i2chid/dwi2c.c",
     r'DBG("i2c: %s at %08lx (ACPI mode)\n",acpipath,base[0])'):
        "ACPI namespace path and mapped controller MMIO base.",
    ("src/i2c/i2chid/dwi2c.c",
     r'kprintf("i2c: %s (00:%02x.%u) is not an LPSS I2C controller\n",acpipath,devfn>>3,devfn&7)'):
        "ACPI namespace path and PCI address of an unsupported controller.",
    ("src/i2c/i2chid/dwi2c.c",
     r'kprintf("i2c: %s: controller does not start\n",acpipath)'):
        "ACPI namespace path of a PCI controller that failed to start.",
    ("src/i2c/i2chid/dwi2c.c",
     r'DBG("i2c: %s = 00:%02x.%u\n",acpipath,devfn>>3,devfn&7)'):
        "ACPI namespace path and matching PCI address.",
    ("src/common/winusb9x/ptp.c",
     r'kprintf("ptp: touchpad, %d contact slot(s), %lu x %lu mm, report %u%s\n",p->nslot,p->xum/1000,p->yum/1000,'
     r'p->repid,p->mode.off>=0?"":", no input mode feature")'):
        "Descriptor contact slots, physical dimensions, report ID and input mode capability.",
    ("src/common/winusb9x/ptp.c",
     r'DBG2("ptp: three-finger swipe, button %d\n",p->tapbtn)'):
        "Pointer button synthesized from a classified touch pad swipe.",
    ("src/common/winusb9x/ptp.c",
     r'DBG2("ptp: buttons %d\n",p->curbtn)'):
        "Decoded physical pointer button mask.",
    ("src/common/winusb9x/ptp.c",
     r'DBG2("ptp: pad button, button %d\n",p->btnheld)'):
        "Pointer button selected from a classified clickpad press.",
    ("src/common/winusb9x/ptp.c",
     r'DBG2("ptp: pad button up, %d contact(s)\n",n)'):
        "Decoded pointer contact count at button release.",
    ("src/common/winusb9x/ptp.c",
     r'DBG2("ptp: tap, button %d\n",p->tapbtn)'):
        "Pointer button synthesized from a classified touch pad tap.",
    ("src/common/winusb9x/ptp.c",
     r'DBG2("ptp: wheel %d %d\n",dz,dw)'):
        "Wheel steps derived from classified touch pad motion.",
    ("src/common/winusb9x/ptp.c",
     r'DBG2("ptp: touch ends, %d finger(s), pointer %ld %ld\n",p->maxn,p->tdx,p->tdy)'):
        "Peak contact count and accumulated pointer motion for a classified touch.",
    ("src/common/winusb9x/ptp.c",
     r'kprintf("ptp: touchpad %ld x %ld, %lu x %lu mm\n",p->xrange,p->yrange,p->xum/1000,p->yum/1000)'):
        "Logical and physical dimensions supplied at touch pad setup.",
    ("src/host/9x/core/hidmouse.c",
     r'kprintf("hidmouse: %s, %d buttons%s\n",m->fx.abs?"tablet / touch screen":"mouse",m->nbtn,'
     r'm->fw.off>=0?", wheel":"")'):
        "Descriptor-derived pointer type, button count and wheel capability.",
    ("src/i2c/i2chid/gpio.c",
     r'DBG("gpio: sideband base %08lx\n",base)'):
        "GPIO sideband MMIO base.",
    ("src/i2c/i2chid/gpio.c",
     r'kprintf("gpio: controller %s not in the ACPI tables\n",path)'):
        "ACPI namespace path missing from the firmware tables.",
    ("src/i2c/i2chid/gpio.c",
     r'kprintf("gpio: %s: no register address\n",path)'):
        "ACPI namespace path for a missing GPIO register address.",
    ("src/i2c/i2chid/gpio.c",
     r'kprintf("gpio: controller %s (%s) not known\n",path,c->hid)'):
        "ACPI namespace path and hardware ID of an unsupported GPIO controller.",
    ("src/i2c/i2chid/gpio.c",
     r'kprintf("gpio: %s: no register address for community %d\n",c->path,bar)'):
        "ACPI controller path and GPIO community index for a missing register address.",
    ("src/i2c/i2chid/gpio.c",
     r'DBG("gpio: %s community %d at %08lx\n",c->path,bar,phys)'):
        "ACPI controller path, GPIO community index and physical address.",
    ("src/i2c/i2chid/gpio.c",
     r'kprintf("gpio: %s: pin %u not mapped\n",path,pin)'):
        "Controller path and unmapped GPIO pin number.",
    ("src/i2c/i2chid/gpio.c",
     r'DBG("gpio: %s pin %u switched to GPIO (CONF0 %08lx)\n",path,pin,r[0])'):
        "Controller path, pin number and GPIO mux configuration register.",
    ("src/i2c/i2chid/gpio.c",
     r'DBG("gpio: %s pin %u = %d (VAL %08lx)\n",path,pin,val,r[2])'):
        "Controller path, pin number, output level and GPIO value register.",
    ("src/i2c/i2chid/gpio.c",
     r'kprintf("gpio: %s pin %u is locked in its native function\n",path,pin)'):
        "Controller path and pin number for a locked GPIO mux.",
    ("src/i2c/i2chid/gpio.c",
     r'DBG("gpio: %s pin %u = %d (PADCTRL0 %08lx)\n",path,pin,val,r[0])'):
        "Controller path, pin number, output level and GPIO pad control register.",
    ("src/i2c/i2chid/gpio.c",
     r'kprintf("gpio: %s pin %u is not in GPIO mode (%08lx)\n",path,pin,v)'):
        "Controller path, pin number and GPIO configuration register.",
    ("src/i2c/i2chid/gpio.c",
     r'DBG("gpio: %s pin %u = %d (%08lx)\n",path,pin,val,*r)'):
        "Controller path, pin number, output level and GPIO configuration register.",
    ("src/i2c/i2chidnt/gpio.c",
     r'UsbLog(LOG_INFO,"gpio: window at %08x is unavailable, polling without GPIO\n",Base)'):
        "Physical base of an unavailable GPIO register window.",
    ("src/i2c/i2chidnt/gpio.c",
     r'UsbLog(LOG_INFO,bar==0?"gpio: P2SB BAR unavailable after unhide attempt, polling without GPIO\n":'
     r'"gpio: P2SB BAR is outside the claimed window, polling without GPIO\n")'):
        "Fixed descriptions of an unavailable or unclaimed GPIO register window.",
    ("src/i2c/i2chidnt/gpio.c",
     r'UsbLog(LOG_INFO,"gpio: %s community %u at %08x not present (%08x %08x)\n",g->Name,i,pa,rev,pad)'):
        "Controller name, GPIO community index, physical address, revision and pad offset.",
    ("src/i2c/i2chidnt/gpio.c",
     r'UsbLog(LOG_ERR,"gpio: controller %s not in the ACPI tables\n",name)'):
        "Controller path missing from the ACPI tables.",
    ("src/i2c/i2chidnt/gpio.c",
     r'UsbLog(LOG_ERR,"gpio: %s (%s) has no memory resource\n",name,hid)'):
        "ACPI namespace path and hardware ID for a missing GPIO resource.",
    ("src/i2c/i2chidnt/gpio.c",
     r'UsbLog(LOG_INFO,"gpio: %s %s uid %u at %08x\n",name,hid,uid,g->Pa[0])'):
        "ACPI namespace path, hardware ID, controller UID and GPIO physical base.",
    ("src/i2c/i2chidnt/gpio.c",
     r'UsbLog(LOG_INFO,"gpio: %s %s (AMD) at %08x\n",name,hid,g->Pa[0])'):
        "ACPI namespace path, hardware ID and AMD GPIO physical base.",
    ("src/i2c/i2chidnt/gpio.c",
     r'UsbLog(LOG_INFO,"gpio: %s %s uid %u: %u communities%s\n",name,hid,uid,n,g->Ok?"":", none reachable")'):
        "ACPI namespace path, hardware ID, UID and reachability of GPIO communities.",
    ("src/i2c/i2chidnt/gpio.c",
     r'UsbLog(LOG_INFO,"gpio: %s %s: unknown controller, pins taken as pads\n",name,hid)'):
        "ACPI namespace path and hardware ID of a controller using the GPIO pad fallback.",
    ("src/i2c/i2chidnt/gpio.c",
     r'UsbLog(LOG_ERR,"gpio: %s %s: controller not supported\n",name,hid)'):
        "ACPI namespace path and hardware ID of an unsupported GPIO controller.",
    ("src/i2c/i2chidnt/gpio.c",
     r'UsbLog(LOG_INFO,"gpio: %s pin %u not in any pad group\n",g->Name,Pin)'):
        "Controller name and GPIO pin number outside the pad groups.",
    ("src/i2c/i2chidnt/gpio.c",
     r'UsbLog(LOG_DBG,"gpio: %s pin %u -> %u (%08x)\n",P->Ctrl,P->Pin,high?1:0,v)'):
        "Controller identity, GPIO pin number, output level and configuration value.",
    ("src/host/9x/setup/ps2pre.h",
     r'sprintf(ps2_export_text+len,"\r\n[%s%s]\r\n%s\r\n%s\r\n",PS2_ENUM_KEY,mouse->id,mouse->desc_line,'
     r'mouse->mfg_line)'):
        "Registry enumeration key, device ID, description and manufacturer.",
    ("src/host/9x/setup/ps2pre.h",
     r"fputs(strchr(ps2_export_text,'\n')+1,pre)"):
        "Validated mouse registry export and enumeration metadata written to a file.",
    ("src/host/9x/setup/ps2pre.h",
     r'fputs("REGEDIT4\r\n",pre)'):
        "Fixed registry export file header.",
    ("src/i2c/i2chid/i2c.c",
     r'kprintf("i2c: %s address %02x: HID %04x:%04x (descriptor at %04x)\n",a?a->seg:"I2C",addr,le16(d->desc+20)'
     r',le16(d->desc+22),d->descreg)'):
        "ACPI segment, bus and register addresses, and descriptor vendor and product IDs.",
    ("src/i2c/i2chid/i2c.c",
     r'kprintf("i2c: interrupt line %s pin %u not readable, polling\n",d->gctl,d->gpin)'):
        "Configured GPIO controller and interrupt pin.",
    ("src/i2c/i2chid/i2c.c",
     r'DBG("i2c: interrupt line %s pin %u follows the device\n",d->gctl,d->gpin)'):
        "Configured GPIO controller and interrupt pin.",
    ("src/i2c/i2chid/i2c.c",
     r'kprintf("i2c: address %02x: not a touchpad, mouse or touch screen\n",addr)'):
        "Probed I2C address.",
    ("src/i2c/i2chid/i2c.c",
     r'kprintf("i2c: %d HID over I2C device(s) in ACPI\n",legacy_count)'):
        "Count of ACPI HID devices.",
    ("src/i2c/i2chid/i2c.c",
     r'kprintf("i2c: %s: controller %s not found\n",a->seg,a->bus)'):
        "ACPI segment and controller identifiers.",
    ("src/smbus/smbtp/smbtp.c",
     r'DBG("smbtp: SMBus host 00:1f.%u at %04x\n",fns[i],smb)'):
        "PCI function and SMBus host I/O base.",
    ("src/smbus/smbtp/smbtp.c",
     r'kprintf("smbtp: RMI4 pad without %s\n",f01_ctl?"a 2D sensor":"F01")'):
        "Fixed label for the missing RMI function.",
    ("src/smbus/smbtp/smbtp.c",
     r'kprintf("smbtp: Synaptics RMI4 over SMBus v%d, F%02x, %d fingers, 0-%ld x 0-%ld, %d interrupt(s)%s\n",v+1'
     r',sensor,nfingers,rmax_x,rmax_y,nirq,btn_len?", buttons":"")'):
        "Version and capabilities after identifying the RMI touch pad functions.",
    ("src/smbus/smbtp/smbtp.c",
     r'kprintf("smbtp: ELAN over SMBus, 0-%ld x 0-%ld, %ld x %ld units/mm\n",emax_x,emax_y,*xres,*yres)'):
        "Dimensions and resolution after the Elan touch pad handshake.",
    ("src/smbus/smbtp/smbtp.c",
     r'kprintf("smbtp: %s pad at %02x does not answer on SMBus, stays on PS/2\n",k==T_SYN?"Synaptics":"ELAN",a)'):
        "Fixed pad type and probed SMBus address.",
}

DOS_STUB = "src/host/9x/dos/winstor.asm"
# Final character writes and the UART divisor writes with DLAB set.
C_PORT_OUTPUT = {
    ("src/host/9x/dos/platdos.c", "plat_putc", "outb(0xE9,(u8)c)"),
    ("src/host/9x/dos/platdos.c", "plat_putc", "outb(com_port,(u8)c)"),
    ("src/host/9x/dos/platdos.c", "ent_init", "outb(0x3F8,1)"),
    ("src/host/9x/vxd/platvxd.c", "plat_putc", "outb(0xE9,(u8)c)"),
    ("src/host/9x/vxd/platvxd.c", "plat_putc", "outb(com_port,(u8)c)"),
    ("src/pci/win4g/w4gplat.c", "plat_putc", "outb(0xE9,(u8)c)"),
    ("src/pci/win4g/w4gplat.c", "plat_putc", "outb(com,(u8)c)"),
    ("src/pci/win4g/w4gplat.c", "w4g_init", "outb(0x3F8,1)"),
    ("src/host/nt/ntos.c", "oslogstr", r"WRITE_PORT_UCHAR((PUCHAR)(ULONG_PTR)DebugPort,'\r')"),
    ("src/host/nt/ntos.c", "oslogstr", "WRITE_PORT_UCHAR((PUCHAR)(ULONG_PTR)DebugPort,(UCHAR)*Str++)"),
    ("src/host/nt/ntos.c", "ntosinit", "WRITE_PORT_UCHAR((PUCHAR)(ULONG_PTR)(DebugPort+0),0x01)"),
}
# The exception marker and hexadecimal digits of exception-frame fields and CR2.
# Match the exact output instructions in their reviewed instruction sequences.
ASM_OUTPUT = {
    "exc_common": r"^\.td:[ \t]+pop esi\n[ \t]+mov al, 'X'\n[ \t]+(out 0E9h, al)\n"
                  + "".join(r"[ \t]+mov eax, " + field + r"\n[ \t]+(call hex32)\n"
                            for field in ("esi", "ebx", "ecx", "edx", "cr2"))
                  + r"^\.halt:[ \t]+cli\n",
    "hex32": r"^hex32:[ \t]+push ecx\n[ \t]+mov ecx, 8\n\.l:[ \t]+rol eax, 4\n"
             r"[ \t]+push eax\n[ \t]+and al, 0Fh\n[ \t]+add al, '0'\n[ \t]+cmp al, '9'\n"
             r"[ \t]+jbe \.d\n[ \t]+add al, 7\n\.d:[ \t]+(out 0E9h, al)\n"
             r"[ \t]+mov \[edi\], al\n[ \t]+mov byte \[edi\+1\], 4Fh\n[ \t]+add edi, 2\n"
             r"[ \t]+pop eax\n[ \t]+loop \.l\n[ \t]+mov al, ' '\n[ \t]+(out 0E9h, al)\n",
}
# These DOS console calls pass fixed messages or file paths to print/printz.
# The direct debug-port inventory above is independent of these calls.
ASM_CONSOLE = {
    (DOS_STUB, "interrupt"): "Fixed unsupported-processor message.",
    (DOS_STUB, "do_init"): "Fixed boot messages about installation and platform capabilities.",
    (DOS_STUB, "load_core"): "Fixed file errors and the core file path.",
    (DOS_STUB, "load_modules"): "Fixed load errors and the module file path.",
    (DOS_STUB, "psp_path"): "Fixed message for a missing embedded core.",
}
SOURCES = {".c", ".h", ".asm", ".inc", ".s"}
ASM = {".asm", ".inc", ".s"}


def mask(match):
    return re.sub(r"[^\n]", " ", match[0])


def normalize(expression):
    return "".join(NORMAL.findall(expression))


def arguments(source, opening):
    """Split a C argument list, retaining its closing position."""
    depth = 0
    start = opening + 1
    args = []
    for token in TOKENS.finditer(source, start):
        char = token[0]
        if char in ("(", "[", "{"):
            depth += 1
        elif char in (")", "]", "}"):
            if depth == 0:
                return args + [source[start:token.start()].strip()], token.end()
            depth -= 1
        elif char == "," and depth == 0:
            args.append(source[start:token.start()].strip())
            start = token.end()
    return [], opening + 1


def assignment_value(body, start):
    depth = 0
    for token in ASSIGNMENT_END.finditer(body, start):
        if token[0] in ("(", "[", "{"):
            depth += 1
        elif token[0] in (")", "]", "}"):
            if not depth:
                return normalize(body[start:token.start()])
            depth -= 1
        elif not depth and token[0] in (",", ";"):
            return normalize(body[start:token.start()])
    return ""


def sink(name, aliases, writers):
    name = name.lower()
    return name in aliases or name in writers or name in RAW or name in FORMATS or PRINT.fullmatch(name)


def port_numbers(operand, constants):
    operand = normalize(operand)
    operand = re.sub(r"^(?:\((?:[A-Za-z_]\w*\**)\))+", "", operand).strip("()").lower()
    pending = [operand]
    seen = set()
    numbers = set()
    while pending:
        value = pending.pop()
        if value in seen:
            continue
        seen.add(value)
        if re.fullmatch(r"0x[0-9a-f]+[ul]*", value):
            number = int(value.rstrip("ul"), 16)
        elif re.fullmatch(r"[0-9][0-9a-f]*h", value):
            number = int(value[:-1], 16)
        elif re.fullmatch(r"\d+[ul]*", value):
            number = int(value.rstrip("ul"), 10)
        else:
            pending.extend(constants.get(value, ()))
            continue
        numbers.add(number)
    return numbers


def debug_port(operand, constants):
    plain = re.sub(r"^(?:\((?:[A-Za-z_]\w*\**)\))+", "", normalize(operand))
    return (plain.strip("()").lower().removesuffix("+0") in SERIAL_NAMES or
            bool(port_numbers(operand, constants) & DEBUG_PORTS))


class Source:
    def __init__(self, path, source):
        self.path = path
        self.asm = Path(path).suffix.lower() in ASM
        self.splices = []
        removed = 0
        for splice in re.finditer(r"\\\r?\n", source):
            self.splices.append(splice.start() - removed)
            removed += len(splice[0])
        source = re.sub(r"\\\r?\n", "", source)
        pattern = ASM_COMMENTS if self.asm else COMMENTS
        self.text = pattern.sub(lambda match: match[0] if match[1] else mask(match), source)
        self.code = re.sub(QUOTED, mask, self.text)
        self.macros = list(MACRO.finditer(self.text))
        self.calls = list(CALL.finditer(self.code)) if not self.asm else []
        self.routines = []
        self.functions = []
        if self.asm:
            labels = list(ASM_LABEL.finditer(self.code))
            for label, end in zip(labels, [m.start() for m in labels[1:]] + [len(self.code)]):
                self.routines.append((label.start(), end, label[1].lower()))
        else:
            braces = {}
            stack = []
            for brace in re.finditer(r"[{}]", self.code):
                if brace[0] == "{":
                    stack.append(brace.start())
                elif stack:
                    braces[stack.pop()] = brace.end()
            for match in FUNCTION.finditer(self.code):
                if match[1] not in {"if", "while", "for", "switch"} and match.end() in braces:
                    end = braces[match.end()]
                    self.routines.append((match.start(), end, match[1].lower()))
                    self.functions.append((match, end))

    def routine(self, offset):
        return next((name for start, end, name in self.routines if start <= offset < end), "")

    def line(self, offset):
        return self.text.count("\n", 0, offset) + sum(splice <= offset for splice in self.splices) + 1

    def port_accesses(self, aliases, constants):
        dx = set()
        for match in ASM_PORT.finditer(self.code):
            if match[4]:
                op, register = match[4].lower(), match[5].lower()
                if op == "mov":
                    values = port_numbers(match[6] or "", constants)
                    if register in {"dl", "dh"}:
                        shift = 8 if register == "dh" else 0
                        mask = 0xFF << shift
                        dx = {(old & ~mask) | ((value << shift) & mask) for old in dx for value in values}
                    else:
                        dx = {value & 0xFFFF for value in values}
                else:
                    shift = 8 if register == "dh" else 0
                    mask = 0xFF if register in {"dl", "dh"} else 0xFFFF
                    delta = 1 if op == "inc" else -1
                    dx = {(old & ~(mask << shift)) | ((((old >> shift) + delta) & mask) << shift) for old in dx}
                continue
            operation = match[1].lower()
            operand = match[2].strip() if operation == "out" else match[3]
            ports = [str(port) for port in dx] if operand.lower() == "dx" else [operand]
            for port in ports:
                yield match.start(), operation, port, ""
        for call in self.calls:
            name = call[1].lower()
            if name not in PORT_READERS and name not in PORT_WRITERS and name not in aliases:
                continue
            args, end = arguments(self.text, call.end())
            for target, operands in resolve_alias(name, args, aliases):
                if operands and (target in PORT_READERS or target in PORT_WRITERS):
                    yield (call.start(), "in" if target in PORT_READERS else "out", operands[0],
                           normalize(self.text[call.start():end]))

    def length_names(self, offset):
        for function, end in self.functions:
            if function.end() < offset < end:
                break
        else:
            return set()
        names = {words[-1] for param in function[2].split(",")
                 if (words := WORD.findall(param)) and LENGTH_NAME.fullmatch(words[-1]) and "*" not in param}
        at_call = None
        invalid = set()
        body = self.code[function.end() + 1:end]
        for assign in ASSIGNMENT.finditer(body):
            position = function.end() + 1 + assign.start()
            if at_call is None and position > offset:
                at_call = names.copy()
            name = assign[1] or assign[5]
            value = assignment_value(body, assign.end()) if assign[2] else ""
            if assign[2] == "-=":
                value = name + "-" + value
            elif (assign[3] or assign[4]) == "--":
                value = name + "-1"
            # The first two bytes of the I2C frame are its length field.
            if ((self.path == I2C_REPORT and function[1] == "Report" and name == "n" and
                 re.fullmatch(r"\s*ULONG\s+", body[:assign.start()]) and value == "GET16(B)") or
                    length_expression(value, names) and (assign[2] in {"=", "-="} or (assign[3] or assign[4]) == "--")):
                names.add(name)
            else:
                names.discard(name)
                invalid.add(name)
        return (at_call if at_call is not None else names) - invalid

    def private_buffer(self, offset, dest, calls):
        for function, end in self.functions:
            if function.end() < offset < end:
                break
        else:
            return False
        body = self.code[function.end():end]
        pending = [dest]
        seen = set()
        while pending:
            name = pending.pop()
            if name in seen:
                continue
            seen.add(name)
            if not WORD.fullmatch(name) or not re.search(r"\bchar\s+[^;{}]*\b" + name + r"\s*\[", body):
                return False
            for pos, _, _, target, args in calls:
                if not function.end() < pos < end:
                    continue
                reads = args[1:] if target in BUFFER_FORMATS else args
                if not any(name in WORD.findall(re.sub(QUOTED, mask, arg)) for arg in reads):
                    continue
                if target not in BUFFER_FORMATS:
                    return False
                pending.append(normalize(args[0]))
        return True

    def printing_calls(self, aliases, writers):
        for call in self.calls:
            name = call[1].lower()
            if not sink(name.lstrip("_"), aliases, writers) and not sink(name, aliases, writers):
                continue
            if any(m.start(1) <= call.start() < m.end() and m[1].lower() in aliases for m in self.macros):
                continue
            args, end = arguments(self.text, call.end())
            prefix = self.code[self.code.rfind("\n", 0, call.start()) + 1:call.start()]
            if (DECLARATION.fullmatch(prefix) and prefix.split()[0] not in {"return", "else", "do"} and
                    self.code[end:].lstrip().startswith(("{", ";"))):
                continue
            key = self.path, normalize(self.text[call.start():end])
            for target, args in resolve_alias(name, args, aliases):
                target = target.lstrip("_")
                if target in PORT_READERS or target in PORT_WRITERS:
                    continue
                if target in {"kdprint", "kdprintex"} and len(args) == 1 and args[0].startswith("("):
                    args, _ = arguments(args[0], 0)
                yield call.start(), name, key, target, args

    def violations(self, aliases, writers, accesses, constants):
        strict = (self.path not in PTR_ONLY and
                  (STRICT_PATH.search(self.path) or STRICT_CONTENT.search(self.code) or
                   self.path.startswith(("src/host/9x/", "src/common/winusb9x/")) and
                   not self.path.startswith("src/host/9x/setup/") and LEGACY_KEY.search(self.code) or
                   any(op == "in" and 0x60 in port_numbers(port, constants) for _, op, port, _ in accesses)))
        asm_output = set()
        if self.path == DOS_STUB:
            for label, pattern in ASM_OUTPUT.items():
                matches = [m for m in re.finditer(pattern, self.text, re.M) if self.routine(m.start()) == label]
                if len(matches) == 1:
                    asm_output.update(matches[0].start(i) for i in range(1, len(matches[0].groups()) + 1))
        for offset, operation, port, call in accesses:
            if operation == "out" and debug_port(port, constants):
                if offset not in asm_output and (self.path, self.routine(offset), call) not in C_PORT_OUTPUT:
                    yield offset, "OUT", "direct write to debug or serial port"
        if self.asm:
            for match in ASM_CALL.finditer(self.code):
                name = match[1].lstrip("_").lower()
                if not sink(name, aliases, writers):
                    continue
                operands = self.text[match.start(2):match.end(2)].lstrip(" \t,").rstrip()
                args, _ = arguments("(" + operands + ")", 0)
                fmt = "".join(part[1:-1] for part in re.findall(QUOTED, args[0] if args else operands))
                key = self.path, normalize(self.text[match.start():match.end()])
                if (forbidden_format(fmt, [normalize(arg) for arg in args[1:]], set()) or
                        strict and key not in EXEMPTIONS and KEY_STATE_TEXT.search(fmt)):
                    yield match.start(), name, "keyboard input format"
                elif strict and (not operands or not args or any(not LITERAL.fullmatch(normalize(arg)) for arg in args)):
                    routine = self.path, self.routine(match.start())
                    if (match.start() not in asm_output and
                            (routine not in ASM_CONSOLE or name not in {"print", "printz"})):
                        yield match.start(), name, "assembler sink call may pass register values"
            return
        calls = list(self.printing_calls(aliases, writers))
        for offset, name, key, target, args in calls:
            if target in BUFFER_FORMATS and args and self.private_buffer(offset, normalize(args[0]), calls):
                continue
            operands = args[FORMATS.get(target, 0):]
            if not operands:
                continue
            fmt = format_text(operands[0])
            values = [normalize(arg) for arg in operands[1:]]
            lengths = self.length_names(offset) if (strict or KEY_TEXT.search(fmt)) and values else set()
            if (forbidden_format(fmt, values, lengths) or
                    strict and key not in EXEMPTIONS and KEY_STATE_TEXT.search(fmt)):
                yield offset, name, "keyboard input format"
            elif strict and key not in EXEMPTIONS:
                if target in RAW or target in writers or not STRING_LITERAL.fullmatch(operands[0]):
                    values.insert(0, normalize(operands[0]))
                if any(not safe_value(value, lengths) for value in values):
                    yield offset, name, "argument outside allow-list: " + key[1]


def format_text(arg):
    return "".join(literal[1:-1] for literal in STRINGS.findall(arg))


def length_value(value, names):
    return (value in names or bool(LENGTH_FIELD.fullmatch(value)) or
            (value.startswith("sizeof(") and arguments(value, 6)[1] == len(value)))


def length_expression(value, names):
    if length_value(value, names):
        return True
    if value.startswith("(") and arguments(value, 0)[1] == len(value):
        return length_expression(value[1:-1], names)
    minimum = re.match(r"(?i)(?:min|minu)\(", value)
    if minimum:
        args, end = arguments(value, minimum.end() - 1)
        if end == len(value) and len(args) == 2:
            return all(length_expression(arg, names) for arg in args)
    depth = 0
    for index, char in enumerate(value):
        if char == "(":
            depth += 1
        elif char == ")":
            depth -= 1
        elif not depth and char == "-" and value[index:index + 2] != "->":
            left, right = value[:index], value[index + 1:]
            return length_expression(left, names) and (right.isdecimal() or length_expression(right, names))
    return False


def forbidden_format(fmt, values, lengths):
    conversions = CONVERSION.findall(fmt.replace("%%", ""))
    if not conversions or not KEY_TEXT.search(fmt):
        return False
    if LENGTH_EVENT.fullmatch(fmt) and len(conversions) == len(values):
        return not (length_value(values[0], lengths) and (len(values) == 1 or values[1] in CLOCKS))
    return not (TIME_EVENT.fullmatch(fmt) and len(conversions) == 1 and len(values) == 1 and values[0] in CLOCKS)


def safe_value(value, lengths):
    return (value in SAFE_NAMES or value in CLOCKS or length_value(value, lengths) or
            bool(LITERAL.fullmatch(value) or STRING_LITERAL.fullmatch(value)))


def collect_aliases(sources, known_sink):
    aliases = {}
    changed = True
    while changed:
        changed = False
        for source in sources:
            for macro in source.macros:
                name = macro[1].lower()
                replacement = macro[3].lstrip()
                params = None if macro[2] is None else [p.strip() for p in macro[2].split(",")]
                if WORD.fullmatch(replacement):
                    targets = [(replacement.lower(), None)]
                else:
                    code = re.sub(QUOTED, mask, replacement)
                    targets = [(call[1].lower(), arguments(replacement, call.end())[0])
                               for call in CALL.finditer(code)]
                for target, args in targets:
                    if name == target or not known_sink(target, aliases):
                        continue
                    entry = (target, params, args)
                    if entry not in aliases.setdefault(name, []):
                        aliases[name].append(entry)
                        changed = True
    return aliases


def resolve_alias(name, args, aliases, seen=frozenset()):
    """Expand ordinary sink macros, including calls inside statement macros."""
    if name not in aliases:
        yield name, args
    elif name not in seen:
        for target, params, operands in aliases[name]:
            expanded = args
            if operands is not None:
                bindings = dict(zip(params or (), args))
                if params and "..." in params:
                    bindings["__VA_ARGS__"] = ", ".join(args[params.index("..."):])
                expanded, _ = arguments("(" + re.sub(
                    QUOTED + r"|[A-Za-z_]\w*", lambda token: bindings.get(token[0], token[0]),
                    ", ".join(operands)) + ")", 0)
            yield from resolve_alias(target, expanded, aliases, seen | {name})


def scan(files):
    sources = [Source(path, source) for path, source in files]
    constants = {}
    for source in sources:
        for macro in source.macros:
            if macro[2] is None:
                value = normalize(macro[3]).strip("()").lower()
                if re.fullmatch(r"\w+", value):
                    constants.setdefault(macro[1].lower(), set()).add(value)
        if source.asm:
            for macro in ASM_CONSTANT.finditer(source.code):
                constants.setdefault((macro[1] or macro[2]).lower(), set()).add(macro[3].lower())

    ports = PORT_READERS | PORT_WRITERS
    port_aliases = collect_aliases(sources, lambda name, aliases: name.lower() in ports or name.lower() in aliases)
    accesses = [list(source.port_accesses(port_aliases, constants)) for source in sources]
    writers = {source.routine(offset) for source, accesses_in_file in zip(sources, accesses)
               for offset, operation, port, _ in accesses_in_file
               if operation == "out" and debug_port(port, constants)}
    writers.discard("")
    aliases = collect_aliases(sources, lambda name, aliases: sink(name, aliases, writers))

    for source, ports in zip(sources, accesses):
        for offset, name, reason in source.violations(aliases, writers, ports, constants):
            yield source.path, source.line(offset), name, reason


def self_test():
    hid = "fixture/input/hidin_fixture.c"
    i2c = "fixture/input/i2chid_fixture.c"
    i2c_ctrl = "src/i2c/i2chidnt/i2cctrl.c"
    ps2 = "fixture/input/ntps2_fixture.c"
    mouse_filters = ("fixture/input/mouse_filter.c",)
    asm = "src/input/report.asm"
    vxd = "src/host/9x/vxd/platvxd.c"
    dos = "src/host/9x/dos/queue.c"
    legacy_i2c = "src/i2c/i2chid/i2c.c"
    dw_i2c = "src/i2c/i2chid/dwi2c.c"
    ptp = "src/common/winusb9x/ptp.c"
    hidmouse = "src/host/9x/core/hidmouse.c"
    smbtp = "src/smbus/smbtp/smbtp.c"
    smbtpnt = "fixture/input/smbtp_fixture.c"
    smbus = "fixture/input/smbus_fixture.c"
    ntos = "src/host/nt/ntos.c"
    statement = '#define TRACE(Len) do { DbgPrint("event %u", Len); } while (0)\n'
    stub = ("exc_common:\n.td:    pop esi\n        mov al, 'X'\n        out 0E9h, al\n"
            + "".join("        mov eax, %s\n        call hex32\n" % field
                      for field in ("esi", "ebx", "ecx", "edx", "cr2"))
            + ".halt:  cli\n")
    boot_format = r'DbgPrint("keyboard report of %u bytes", Len);'
    i2c_length = r'UsbLog(LOG_TRACE, "i2c: %s report of %u bytes\n", h->Name, n);'
    i2c_header = 'void Report(I2C_HID *h, const UCHAR *B, ULONG Len) { ULONG n = GET16(B); '
    smbus_read = ('int error = SMB_OK, r = SMB_OK; '
                  'if (St & ST_ERRORS) error = ErrCode(St); else r = HIN(h, I_HSTDAT0); ')
    smbus_error = (r'UsbLog(LOG_DBG, "smbus: %s: address %02x command %02x (%u) failed %d, status %02x\n",'
                   r' h->Name, HIN(h, I_HSTADD) >> 1, HIN(h, I_HSTCMD), h->Op, error, St);')
    fifo_trace = ('for (i = 0; i < Len; i++) { Buf[i] = (UCHAR)RD(c, DW_DATA_CMD); '
                  'UsbLog(LOG_DBG, "i2c: received %02x", Buf[i]); }')
    pre_aux_trace = ('UCHAR b = READ_PORT_UCHAR((PUCHAR)0x60); '
                     'UsbLog(LOG_DBG, "ps2 filter: received %02x", b); '
                     'if (st & 0x20) return b;')
    splice = (hid, '/* continued \\\ncomment */\nDbgPrint("event %u", cur[0]);')
    bad = [
        (i2c_ctrl, fifo_trace),
        (dw_i2c, 'while (got < rn) { if (bus_read(c, IC_DATA_CMD, &value)) return -1; '
                 'DBG("i2c: received %02x", (u8)value); rbuf[got++] = (u8)value; }'),
        (ptp, 'void ptp_input(struct ptp *p, const u8 *r, u32 len) { '
              'DBG("ptp: received %02x", r[0]); if (p->repid && (!len || r[0] != p->repid)) return; }'),
        (hidmouse, 'static void mouse_report(struct hiddev *h, const u8 *r, u32 len) { '
                   'DBG("hidmouse: received %02x", r[0]); if (h->repid && r[0] != h->repid) return; }'),
        *((path, pre_aux_trace) for path in mouse_filters),
        (smbus, smbus_read + smbus_error.replace("error, St", "r, St")),
        (smbus, smbus_read + 'UsbLog(LOG_DBG, "smbus: responder byte %02x", r); ' + smbus_error),
        (hid, 'UsbLog(LOG_TRACE, "left shift down");'),
        (hid, 'DbgPrint("right CTRL held");'),
        (hid, 'DbgPrint("right Control held");'),
        (hid, 'DbgPrint("ALT released");'),
        (hid, 'DbgPrint("caps lock on");'),
        (hid, 'DbgPrint("num lock off");'),
        (hid, 'DbgPrint("scroll " "lock toggled");'),
        (hid, 'DbgPrint("key down");'),
        (hid, 'DbgPrint("key up");'),
        (hid, 'DbgPrint("key press");'),
        (ps2, 'DbgPrint("make");'),
        (asm, 'invoke DbgPrint, "break"'),
        (hid, r'UsbLog(LOG_TRACE, "kbd report %02x %02x %02x at %u ms\n", cur[0], cur[2], cur[3], OsTimeMs());'),
        (hid, r'UsbLog(LOG_TRACE, "typematic %02x at %u ms\n", RepCode, now);'),
        (i2c, r'UsbLog(LOG_TRACE, "i2c: %s report %02x %02x %02x %02x (%u)\n", h->Name, B[0], B[1], B[2], B[3], n);'),
        (ps2, r'UsbLog(LOG_INFO, "ps2: keyboard self test %x\n", r);'),
        (ps2, r'UsbLog(LOG_INFO, "ps2: controller ccb %02x, keyboard %s, mouse %s (aux test %d, id %u%s%s)\n",'
              ' ccb, Ps.Kbd ? "yes" : "no", Ps.Aux ? "yes" : "no", t, Ps.MouseId,'
              ' Ps.Native ? ", touch pad " : "", Ps.Native ? Ps.Pad.Name : "");'),
        (hid, 'int value = cur[0]; UsbLog(LOG_INFO, "event %u", value);'),
        (hid, '#define SEND Trace\n#define Trace(lev, value) UsbLog(lev, "event %u", value)\nSEND(LOG_INFO, r);'),
        (hid, 'UsbLog\\\n(LOG_INFO, "event %u", r);'),
        (hid, 'KdPrint((/* comment */ "received %u",\n (unsigned)(h->Prev[3])));'),
        (hid, 'UsbFormat(line, sizeof(line), "input %u", *Buf); UsbLog(LOG_DBG, "%s", line);'),
        (asm, 'invoke DbgPrint, "input %02x", [Report] ; comment'),
        (asm, 'mov al, [Report]\nnop\nout 0E9h, al'),
        (asm, 'mov dx, 0e9h\nmov al, [Report]\nnop\nout dx, al'),
        ("src/common/util.c", 'DbgPrint("scan " "code %d", value);'),
        ("src/common/util.c", 'int value = _inp(0x60); DbgPrint("event %d", value);'),
        ("src/common/util.c", 'void SendByte(int c) { _outp(0xE9, c); }'),
        (hid, 'plat_putc((char)value);'),
        (hid, '#define DEBUG_CHAR plat_putc\nDEBUG_CHAR(value);'),
        (hid, 'DbgPrint("keyboard report of %u bytes", B[0]);'),
        (hid, 'DbgPrint("event length %u", n);'),
        (hid, 'DbgPrint("event length %u", sizeof(Rep) + read_byte(B));'),
        (hid, 'return DbgPrint("event %u", r);'),
        (hid, 'else DbgPrint("event %u", r);'),
        (asm, 'call plat_putc'),
        ("src/common/log.asm", "invoke DbgPrint, 'modifier %d', eax"),
        (hid, 'DbgPrint(known ? "attached" : buf);'),
        (hid, '#define DEBUG_PORT 0xE9\n#define Store _outp\nStore(DEBUG_PORT, r);'),
        (vxd, 'void Send(void) { kq_put(0xD2, sample); kprintf("event %u", sample); }'),
        (dos, 'void Send(void) { int sample = inb(0x60); kprintf("event %u", sample); }'),
        (dos, 'void Send(void) { int scan_byte; kprintf("event %u", scan_byte); }'),
        (legacy_i2c, 'DBG("event %u", rep[0]);'),
        (smbtp, 'DBG("smbtp: RMI SMBus version byte %d\\n", v);'),
        (smbtpnt, 'UsbLog(LOG_INFO, "smbus: %s: unknown RMI SMBus version %u\\n", p->Name, p->SmbVersion);'),
        (vxd, 'void Send(void) { outb(0x3F8, scan_byte); }'),
        (vxd, 'void Send(void) { outb(com_port, scan_byte); }'),
        (ntos, 'void OsLogStr(void) { WRITE_PORT_UCHAR((PUCHAR)(ULONG_PTR)DebugPort, scan_byte); }'),
        (hid, statement + 'TRACE(cur[0]);'),
        (hid, 'void Log(int Len) { Len = cur[0]; ' + boot_format + ' }'),
        (hid, 'void Log(void) { int Len = cur[0]; ' + boot_format + ' }'),
        (i2c, i2c_header + 'n = B[0]; ' + i2c_length + ' }'),
        (asm, 'mov dx, 0E9h\nentry:\nmov al, [Report]\nout dx, al'),
        (asm, 'mov dx, 0E8h\ninc dx\nout dx, al'),
        (asm, 'mov dx, 3F9h\ndec dl\nout dx, al'),
        (DOS_STUB, stub + '        mov al, [ScanByte]\n        out 0E9h, al'),
        (DOS_STUB, stub.replace("mov al, 'X'", "mov al, [ScanByte]")),
        (DOS_STUB, stub + "        mov eax, [ScanByte]\n        call hex32"),
        (hid, '#define TRACE_BYTE(x) do { outb(0x3F8, x); } while (0)\nTRACE_BYTE(cur[0]);'),
        (hid, 'void Parse(void) { char buf[32]; sprintf(buf, "event %u", cur[0]); DbgPrint("%s", buf); }'),
        splice,
    ]
    good = [
        (dw_i2c, r'DBG("i2c: %08lx: component type %08lx, not a DesignWare I2C\n", phys, rd(c, IC_COMP_TYPE));'),
        (ptp, r'DBG2("ptp: touch ends, %d finger(s), pointer %ld %ld\n", p->maxn, p->tdx, p->tdy);'),
        (hidmouse, r'kprintf("hidmouse: %s, %d buttons%s\n", m->fx.abs ? "tablet / touch screen" : "mouse", '
                   r'm->nbtn, m->fw.off >= 0 ? ", wheel" : "");'),
        (i2c_ctrl, r'UsbLog(LOG_INFO, "acpi: %s (%s) HID over I2C at %02x on %s, %u kHz%s\n", '
                   r'd.Name, hid, addr, ctrl[0] ? ctrl : "?", speed / 1000, '
                   r'tmp.NRegs ? "" : ", descriptor register unknown");'),
        (hid, 'DbgPrint("alternate register window");'),
        ("src/common/util.c", 'DbgPrint("break in continuation");'),
        (hid, r'void Log(int Len) { UsbLog(LOG_TRACE, "kbd report of %u bytes at %u ms\n", Len, OsTimeMs()); }'),
        (hid, r'UsbLog(LOG_TRACE, "typematic at %u ms\n", now);'),
        (i2c, i2c_header + 'n -= 2; ' + i2c_length + ' }'),
        (ps2, r'UsbLog(LOG_INFO, "ps2: keyboard self test success reply missing\n");'),
        (hid, 'void Log(void) { int Len = sizeof(rep); ' + boot_format + ' }'),
        (hid, 'DbgPrint("keyboard report of %u bytes", sizeof(Rep));'),
        (hid, 'DbgPrint("keyboard report of %u bytes", Report->Length);'),
        (hid, '/* UsbLog(LOG_TRACE, "bytes %x", Rep[2]); */\nUsbLog(LOG_INFO, "keyboard attached");'),
        (hid, 'DbgPrint("modifier: 100%%");'),
        (asm, 'invoke DbgPrint, "controller present"'),
        (hid, 'DbgPrint("literal /* comment */ // text"); // KdPrint(("input %u", Rep[0]));'),
        (DOS_STUB, stub),
        (hid, '#define QUEUE_BYTE(x) do { outb(0x60, x); } while (0)\nQUEUE_BYTE(cur[0]);'),
        (vxd, 'void Send(void) { kq_put(0xD2, sample); kprintf("event"); }'),
        (dos, 'void Send(void) { int sample = inb(0x60); kprintf("event"); }'),
        (dos, 'void Send(void) { int scan_byte; kprintf("event"); }'),
        (legacy_i2c, r'DBG("i2c: interrupt line %s pin %u follows the device\n", d->gctl, d->gpin);'),
        (smbtp, r'DBG("smbtp: an unknown RMI SMBus version\n");'),
        (vxd, 'void plat_putc(char c) { outb(com_port, (u8)c); }'),
        (ntos, r"void OsLogStr(void) { WRITE_PORT_UCHAR((PUCHAR)(ULONG_PTR)DebugPort, '\r'); }"),
        (vxd, 'void Send(void) { outb(0x60, scan_byte); }'),
        (hid, statement + 'TRACE(3);'),
        (hid, 'void Log(int Length) { int Len = min(Length, sizeof(rep)) - 2; ' + boot_format + ' }'),
        (hid, 'void Log(void) { int Len = Report->Length; ' + boot_format + ' }'),
        (asm, 'mov dx, 0E9h\nentry:\nmov dl, 60h\nout dx, al'),
        (asm, 'mov dx, 5Fh\ninc dx\nout dx, al'),
        (asm, 'mov dx, 0E9h\nmov dh, 1\nout dx, al'),
        (hid, 'void Parse(void) { char buf[32]; sprintf(buf, "scan code %u", cur[0]); Use(buf); }'),
        (hid, '/* continued \\\ncomment */\nDbgPrint("event");'),
    ]
    marker = (r'kprintf("vxd: marker version %04x caps %08lx\n", '
              r'WIN_VERSION, (unsigned long)PLAT_BUILD_CAPS);')
    key_path = "void Send(void) { kq_put(0xD2, sample); "
    good.append((vxd, key_path + marker + " }"))
    bad.append((vxd, key_path + marker.replace("PLAT_BUILD_CAPS", "sample") + " }"))
    message = r'kprintf("vxd: message %s vm=%08lx\n", name, vm);'
    good.append((vxd, key_path + message + " }"))
    bad.append((vxd, key_path + message.replace("name, vm", "name, sample") + " }"))
    writer = ("src/host/9x/dos/platdos.c", "void plat_putc(char c) { outb(0xE9, (u8)c); }")
    failures = 0
    for expected, examples in ((True, bad), (False, good)):
        for index, example in enumerate(examples, 1):
            results = list(scan([writer, example]))
            if bool(results) != expected or (example == splice and [item[1] for item in results] != [3]):
                print("FAIL keylog self-test case %d (expected %s): %s" %
                      (index, "flag" if expected else "pass", results))
                failures += 1
    if not failures:
        print("keylog self-test PASS (%d cases)" % (len(bad) + len(good)))
    return int(bool(failures))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[4])
    args = parser.parse_args()
    if args.self_test:
        return self_test()
    src = args.root / "src"
    if not src.is_dir():
        parser.error("source tree missing: %s" % src)
    files_to_check = []
    for folder, dirs, files in os.walk(src):
        dirs[:] = sorted(d for d in dirs if d.lower() != "test")
        for filename in sorted(files):
            path = Path(folder) / filename
            if path.suffix.lower() in SOURCES:
                files_to_check.append((path.relative_to(args.root).as_posix(), path.read_text(encoding="latin-1")))
    findings = list(scan(files_to_check))
    for path, line, name, reason in findings:
        print("%s:%d: %s: %s" % (path, line, name, reason))
    print("keylog source check %s" % ("FAIL (%d findings)" % len(findings) if findings else "PASS"), flush=True)
    return int(bool(findings))


if __name__ == "__main__":
    raise SystemExit(main())
