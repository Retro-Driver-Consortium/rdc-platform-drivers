/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * HID over I2C device described the way notebook firmware does it: External
 * objects, module-level If / Else, names with expressions, a region with a
 * computed base, the answer of _OSI kept in a name, address and identifier
 * set by _INI, _STA from a global name and _CRS built at run time.
 */
DefinitionBlock ("", "SSDT", 2, "RDC", "I2CREAL", 0x00000001)
{
    External (\_SB.PCI0.SA8, DeviceObj)
    External (\_SB.PCI0.NONE, DeviceObj)
    External (\MISF, MethodObj)
    External (\MISN, IntObj)

    If (CondRefOf (\MISN))
    {
        Name (\RDC1, One)
    }
    Else
    {
        Name (\RDC0, Zero)
    }

    Name (\RDSY, Zero)
    Name (\RDTY, Zero)
    Name (\RDBA, 0x000E0000)
    Name (\RDGU, ToUUID ("3cdff6f7-4267-4555-ad05-b30a3d8938de"))
    OperationRegion (\RDRG, SystemMemory, Add (RDBA, 0x10), 0x04)
    Field (\RDRG, AnyAcc, Lock, Preserve)
    {
        RDB0, 3,
        RDB1, 13,
        RDW1, 16
    }

    If (LEqual (RDC0, Zero))
    {
        Store (One, RDTY)
    }

    If (LEqual (RDTY, One))
    {
        Scope (\_SB.PCI0.SA8)
        {
            Name (RDLK, "\\_SB.PCI0.SA8")
            Method (_INI, 0, Serialized)
            {
                Store (0x07D0, RDSY)
                If (CondRefOf (\_OSI, Local0))
                {
                    If (\_OSI ("Windows 2001")) { Store (0x07D1, RDSY) }
                    If (\_OSI ("Windows 2009")) { Store (0x07D9, RDSY) }
                    If (\_OSI ("Windows 2012")) { Store (0x07DC, RDSY) }
                    If (\_OSI ("Windows 2015")) { Store (0x07DF, RDSY) }
                }
            }
        }
    }

    If (CondRefOf (\_SB.PCI0.NONE))
    {
        Scope (\_SB.PCI0.NONE)
        {
            Device (WRNG)
            {
                Name (_HID, "PNP0C50")
                Name (_CRS, ResourceTemplate ()
                {
                    I2cSerialBusV2 (0x0015, ControllerInitiated, 0x00061A80, AddressingMode7Bit,
                        "\\_SB.PCI0.SA8", 0x00, ResourceConsumer, , Exclusive)
                })
            }
        }
    }

    /* A term no reader without the missing table can execute. */
    If (CondRefOf (\MISF))
    {
        \MISF ()
    }

    Scope (\_SB.PCI0.SA8)
    {
        Method (RDSP, 2, Serialized)
        {
            Name (RBUF, ResourceTemplate ()
            {
                I2cSerialBusV2 (0x0000, ControllerInitiated, 0x00061A80, AddressingMode7Bit,
                    "\\_SB.PCI0.SA8", 0x00, ResourceConsumer, _Y00, Exclusive)
            })
            CreateWordField (RBUF, _Y00._ADR, RADR)
            CreateDWordField (RBUF, _Y00._SPE, RSPE)
            Store (Arg0, RADR)
            Store (Arg1, RSPE)
            Return (RBUF)
        }

        Method (RDHD, 5, Serialized)
        {
            If (LEqual (Arg0, RDGU))
            {
                Switch (ToInteger (Arg2))
                {
                    Case (Zero)
                    {
                        If (LEqual (Arg1, One)) { Return (Buffer (One) { 0x03 }) }
                    }
                    Case (One)
                    {
                        Return (Arg4)
                    }
                }
            }
            Return (Buffer (One) { 0x00 })
        }

        Device (TCH0)
        {
            Name (HID2, Zero)
            Name (BADR, Zero)
            Name (SPED, 0x00061A80)
            Name (_HID, "XXXX0000")
            Name (_CID, "PNP0C50")
            Name (_S0W, 0x04)
            Name (RTAB, Package ()
            {
                Package () { 0x10, 0x15, 0x01, "RDCT0010" },
                Package () { 0x20, 0x2C, 0x20, "RDCT0020" }
            })
            Method (_INI, 0, NotSerialized)
            {
                Store (Zero, Local0)
                While (LLess (Local0, SizeOf (RTAB)))
                {
                    Store (DerefOf (Index (RTAB, Local0)), Local1)
                    If (LEqual (DerefOf (Index (Local1, Zero)), 0x20))
                    {
                        Store (DerefOf (Index (Local1, One)), BADR)
                        Store (DerefOf (Index (Local1, 0x02)), HID2)
                        Store (DerefOf (Index (Local1, 0x03)), _HID)
                    }
                    Increment (Local0)
                }
            }

            Method (_STA, 0, NotSerialized)
            {
                If (LAnd (LGreaterEqual (RDSY, 0x07D1), LEqual (RDTY, One)))
                {
                    Return (0x0F)
                }
                Return (Zero)
            }

            Method (_CRS, 0, Serialized)
            {
                Name (RINT, ResourceTemplate () {})
                Return (ConcatenateResTemplate (RDSP (BADR, SPED), RINT))
            }

            Method (_DSM, 4, NotSerialized)
            {
                Return (RDHD (Arg0, Arg1, Arg2, Arg3, HID2))
            }
        }
    }
}
