/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The rest of the machine for i2creal.asl: PCI root, I2C controller, GPIO
 * controller and embedded controller, with methods an interpreter must
 * refuse or end by itself.
 */
DefinitionBlock ("", "DSDT", 2, "RDC", "I2CREAL", 0x00000001)
{
    External (\ABSN, IntObj)

    OperationRegion (NVSR, SystemMemory, 0x50002000, 0x20)
    Field (NVSR, AnyAcc, Lock, Preserve)
    {
        NVLK, 8
    }
    Field (NVSR, AnyAcc, NoLock, Preserve)
    {
        Offset (0x04),
        NVB0, 1,
        NVB1, 7,
        NVW0, 16
    }
    OperationRegion (MMIO, SystemMemory, 0x50003000, 0x20)
    Field (MMIO, DWordAcc, NoLock, Preserve)
    {
        MRG0, 32,
        MRG1, 32
    }
    OperationRegion (FARM, SystemMemory, 0x60000000, 0x10)
    Field (FARM, DWordAcc, NoLock, Preserve)
    {
        FAR0, 32
    }
    OperationRegion (SMIP, SystemIO, 0xB2, 0x02)
    Field (SMIP, ByteAcc, NoLock, Preserve)
    {
        APMC, 8
    }
    OperationRegion (DBGP, SystemIO, 0x80, 0x01)
    Field (DBGP, ByteAcc, NoLock, Preserve)
    {
        PCOD, 8
    }
    OperationRegion (HIGH, SystemMemory, 0xFED40000, 0x10)
    Field (HIGH, DWordAcc, NoLock, Preserve)
    {
        HIG0, 32
    }
    Mutex (MTX0, 0)
    Name (SURE, One)
    Name (DUBT, One)
    Name (CNT0, Zero)

    /* The predicate reads chipset registers: either branch may be the one. */
    If (LEqual (HIG0, One))
    {
        Store (0x02, DUBT)
        Name (ONE1, 0x11)
    }
    Else
    {
        Name (TWO2, 0x22)
    }
    /* A name of a table that is not there, then an ordinary definition. */
    Store (ABSN, SURE)
    Name (AFTR, 0x33)

    Scope (\_SB)
    {
        Device (PCI0)
        {
            Name (_HID, EisaId ("PNP0A08"))
            Name (_CID, EisaId ("PNP0A03"))
            Name (_BBN, Zero)
            Device (SA8)
            {
                Method (_ADR, 0, NotSerialized) { Return (0x00150000) }
            }
            Device (EC0)
            {
                Name (_HID, EisaId ("PNP0C09"))
                OperationRegion (ECRM, EmbeddedControl, Zero, 0x10)
                Field (ECRM, ByteAcc, NoLock, Preserve) { ECB0, 8 }
            }
        }
    }

    Method (WCAP, 0, NotSerialized)
    {
        Store (0x5A, NVW0)
        Store (One, NVB1)
        Store (0x12, PCOD)
        Return (Add (NVW0, NVB1))
    }
    Method (WTWO, 0, NotSerialized)     /* a write that is allowed, then one that is not */
    {
        Increment (CNT0)
        Store (0x77, MRG0)
        Store (0x77, FAR0)
    }
    Method (WONE, 0, NotSerialized)
    {
        Increment (CNT0)
        Store (0x66, MRG1)
        Return (MRG1)
    }
    Method (WMTX, 0, NotSerialized)
    {
        Acquire (MTX0, 0xFFFF)
        Store (0x55, MRG0)
        Release (MTX0)
    }
    Method (WGLK, 0, NotSerialized)
    {
        Acquire (\_GL, 0xFFFF)
        Release (\_GL)
        Return (One)
    }
    Method (WLCK, 0, NotSerialized) { Store (One, NVLK) }
    Method (WSMI, 0, NotSerialized) { Store (0xE1, APMC)  Return (One) }
    Method (RDEC, 0, NotSerialized) { Return (\_SB.PCI0.EC0.ECB0) }
    Method (POLL, 0, NotSerialized) { While (LNotEqual (MRG0, 0x99)) { Sleep (1) } Return (One) }
    Method (SPIN, 0, NotSerialized) { While (One) { Noop } }
    Method (SELF, 1, NotSerialized) { Return (SELF (Add (Arg0, One))) }
    Method (GROW, 0, NotSerialized)
    {
        Store (Buffer (0x1000) {}, Local0)
        While (One) { Store (Concatenate (Local0, Local0), Local0) }
    }
    Method (RDUB, 0, NotSerialized) { Return (DUBT) }
    Method (RSUR, 0, NotSerialized) { Return (SURE) }
    Method (MATH, 0, NotSerialized)
    {
        Name (BUF0, Buffer (0x04) { 0x01, 0x02, 0x03, 0x04 })
        CreateWordField (BUF0, One, WRD0)
        CreateBitField (BUF0, Zero, BIT0)
        Store (0xAABB, WRD0)
        Store (Zero, BIT0)
        Store (Zero, Local1)
        Store (Zero, Local0)
        While (One)
        {
            Increment (Local0)
            If (LEqual (Local0, 0x03)) { Continue }
            If (LGreater (Local0, 0x05)) { Break }
            Add (Local1, Local0, Local1)
        }
        /* 1 + 2 + 4 + 5 = 12, BUF0 = 00 BB AA 04 */
        Divide (0x64, 0x07, Local2, Local3)
        If (LAnd (LEqual (Local1, 0x0C), LAnd (LEqual (Local2, 0x02), LEqual (Local3, 0x0E))))
        {
            Return (BUF0)
        }
        Return (Zero)
    }
    Method (BYRF, 1, NotSerialized) { Store (0x7E, Index (Arg0, One)) }
    Name (RBUF, Buffer (0x02) { 0x01, 0x02 })
    Method (REFB, 0, NotSerialized) { BYRF (RBUF)  Return (DerefOf (Index (RBUF, One))) }
    Method (WIDE, 0, NotSerialized) { Return (ShiftLeft (One, 0x24)) }
}
