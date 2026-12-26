# Documentation

The documents of this repository, grouped by what the reader wants:

- [Using the drivers](using/README.md): installing each driver that has a
  built image, its settings and its limits.
- [The drivers and their state](driver-state.md): what each driver is for,
  its systems and its readings.
- [Build and test](build-and-test.md): the toolchains, how each driver and
  host builds, and how tests are run.
- [Roadmap](roadmap.md): release 1 and release 2, their phases and tasks,
  each with its state and the design record it follows.
- [Design records](design/README.md): one numbered record per host or
  driver design, agreed before its code is written.
- [Test records](testing/README.md): what was run, on what, and what was
  read.
- [Issues](issues/README.md): known problems, one file each.
- [Legal and provenance](legal-provenance.md): where the code came from and
  the licence it is distributed under; [`NOTICE.md`](../NOTICE.md) lists
  the files with other sources or licence lines.

Each driver's own `README.md` (under `src/<class>/<driver>/`) lists its
files and where each came from, how it builds, and its status.

The NT pages cover the platform providers. NT input drivers are documented
in rdc-winhid under record 0018, slice P-NT.
