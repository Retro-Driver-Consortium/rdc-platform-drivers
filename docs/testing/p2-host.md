# Windows 3.x enhanced-mode host tests

| Check | Exit code |
|---|---:|
| Build only | 0 |
| Build in the full host run | 0 |
| Full host suite | 0 |

The Windows 3.x lifecycle fixture passed 1,165 checks. The Windows 9x
lifecycle and Have Disk fixtures passed 1,524 and 162 checks.

PLAT.386 file version 0.3.2.0 reports API version 0123h and capability
word 80000062h. The LE image check resolves the two service targets
through the exported DDB with device ID 6D41h and init order
0A0000000h. Service 1 calls the linked bus accessor. The negative cases
cover old file versions, the INPUT bit, the 0122h API version, a
changed init order and invalid service targets. The map check rejects
retired input objects, entry points and decorated symbols. It also
checks that the 386 image omits the 9x poll kick, coexistence wrapper,
PCI registry walk, Configuration Manager and registry wrappers, heap-free
thunk and the legacy core IRQ entry. The linked priority-event wrapper is
checked for the Windows 3.1 service ordinal, all six register arguments
and the returned handle.

The lifecycle fixture starts Device_Init from the DOS resident control
block and verifies the DMA pool, V86 callback and DOS markers. Service
1 returns NULL while BSS initialization is pending and advertises the
size and version of the initialized table. V86 function 20h supplies
the table and RDCP signature in the system VM and refuses a DOS box.
Guard-page fixtures check truncated native and logical tables. The
fixture invokes the linked PM and V86 DDB entries with seeded client
register frames. It also invokes the V86 callback captured at
Device_Init and verifies the simulated far return. PM function 0
supplies the version, state and word. PM functions 1 through 4 return
FFFFh with carry set.

The timer and V86 function 2 queue a priority event directly to the
system VM using the Windows 3.1 flags for waiting on STI, waiting
until the VMM critical section is free and always scheduling. The
fixture holds the saved callback while the critical section is owned,
then dispatches it through the production bridge when the section is
released. It independently rejects a wrong callback VM, a wrong current
VM and a stale reference, then dispatches the genuine callback. Function 2
returns zero when queued and FFFFh when refused.
A DOS-box request leaves the poll, legacy owner start and client
notification to the system-VM callback. Function 1 answers the DOS
information request synchronously.

Timeout fixtures cover failed event allocation and a queued event whose
timer retry still fails. A joint timer and event allocation failure closes
poll admission immediately and reserves suspension. A recurring Windows
3.1 VMM idle callback installed at Device_Init drains the reservation
with interrupts enabled, the system VM current and the VMM critical
section free. The DOS-box case restores both allocators and completes
through idle without an API request or another initialization message.
The system-VM case holds VMM critical through the timeout, PM calls
(including a refused function), V86 function 2, Sys_VM_Init and an idle
callback. Suspension completes on idle after release. The fixture checks
the system VM in both the client callback and the controller stop.

A timer lost during a poll is retried when that poll returns. The owner
fixture checks the completed fallback ACK mask and the 15h candidate in
the bus table inventory. PM function 0 reports EBX=0 after suspension
and EBX=1 after resume. System_Exit and Sys_Critical_Exit close admission,
cancel pending work, retire the I2C owner, notify the client and clear
the DOS resident's V86 entry. Replaying idle, event and timer callbacks
after handback neither polls nor rearms the timer.

The DOS loader pairs with the core through its version dword at offset
72. Enhanced-mode startup passes the resident control block through the
1605h startup information. A standalone PLAT.386 block uses the
enhanced-mode version and word. The DOS-backed block keeps the DOS pair
markers.

| Image | Bytes | SHA-256 | Comparison with dev 302df25 |
|---|---:|---|---|
| PLATCORE.BIN | 101544 | `1133d5ca949f0cbd167a626a863e7c23bdaf2c9b8217fd750262f7466ff791fc` | Byte-identical |
| PLATDRV.SYS | 18128 | `ef8b810e769b2930201ea76c9ace843e6462d6557164f2b9d77fb6428ce80964` | Byte-identical |
| PLAT.386 | 118164 | `84e58f67eef21769b3cf1e36be78f70147aae618e02c0530ab20c59389c3a753` | Previously 172648 bytes, `fc9d793ec255be565bd45116bbdd8844926736f2c63ddc28daf6f65c98b73238` |
| PLAT.VXD | 147019 | `81e8308f64f0a54a05014e0be86fe856829483c05bc4c475b0b29fd6d3b881ff` | Byte-identical |

The baseline was rebuilt from dev 302df25. Enhanced-mode guest
qualification and Platform Setup admission are pending.
