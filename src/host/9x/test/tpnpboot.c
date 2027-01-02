/* tpnpboot.c - pnpboot.c: who may start an I2C controller without a device node. A small
   device tree and registry stand in for those of Windows. */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include "tvxdstub.h"
#include "usb.h"
#include "vxd.h"
#include "pnpint.h"

int strcmp(const char *a, const char *b);
void strlcpy(char *d, const char *s, u32 n)
{
    for (; n > 1 && *s; n--) *d++ = *s++;
    if (n) *d = 0;
}

static int checks, fails;
static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        fails++;
        printf("FAIL %s\n", what);
    }
}

/* ---- Windows ---- */
static struct node { int up; const char *id; u32 base, len; int config; } tree[] = {
    { -1, "HTREE\\ROOT\\0", 0, 0, 1 },
    { 0, "ROOT\\*PNP0C01\\0000", 0xFE000000UL, 0x1000000UL, 1 },   /* the system board may cover it */
    { 0, "ACPI\\*PNP0A03\\0", 0, 0, 1 },
    { 2, "PCI\\VEN_8086&DEV_0F31\\BUS_00&DEV_02&FUNC_00", 0xC0000000UL, 0x10000000UL, 1 },
    { 2, "PCI\\VEN_8086&DEV_0F48\\BUS_00&DEV_1C&FUNC_00", 0xD0000000UL, 0x100000UL, 1 },
    { 4, "PCI\\VEN_10EC&DEV_8168\\BUS_01&DEV_00&FUNC_00", 0xD0000000UL, 0x1000UL, 1 },
    { 2, "ACPI\\80860F41\\1", 0xFED81000UL, 0x1000UL, 1 },
    { 0, "ACPI\\*PNP0C02\\0", 0xFED00000UL, 0x100000UL, 1 },
    { 0, "MONITOR\\X\\0", 0, 0, 0 },
};
#define NODES ((int)ARRAY_SIZE(tree))
static int n_calls, endless, no_tree;
static u32 no_config = 0x0E, second, alias, small;

u32 __cdecl cm_locate_devnode(u32 *pdn, const char *id, u32 flags)
{
    (void)flags;
    n_calls++;
    *pdn = 100;
    return id || no_tree ? CR_FAILURE : CR_SUCCESS;
}
static u32 find(u32 *pdn, int from, int up)
{
    for (; from < NODES; from++)
        if (tree[from].up == up) {
            *pdn = 100 + from;
            return CR_SUCCESS;
        }
    return CR_NO_SUCH_DEVNODE;
}
u32 __cdecl cm_get_child(u32 *pdn, u32 dn, u32 flags) { (void)flags; return find(pdn, 0, (int)dn - 100); }
u32 __cdecl cm_get_sibling(u32 *pdn, u32 dn, u32 flags)
{
    (void)flags;
    if (endless) {
        *pdn = dn;
        return CR_SUCCESS;
    }
    return find(pdn, (int)dn - 99, tree[dn - 100].up);
}
u32 __cdecl cm_get_device_id(u32 dn, char *buf, u32 len, u32 flags)
{
    (void)flags;
    strlcpy(buf, tree[dn - 100].id, len);
    return CR_SUCCESS;
}
u32 __cdecl cm_get_alloc_log_conf(struct cmconfig *c, u32 dn, u32 flags)
{
    (void)flags;
    if (alias && dn == alias) dn = 108;
    if (!tree[dn - 100].config) return no_config;
    c->nmem = tree[dn - 100].len != 0;
    c->membase[0] = tree[dn - 100].base;
    c->memlen[0] = tree[dn - 100].len;
    if (second && dn == 106) {
        c->nmem = 2;
        if (small) c->memlen[0] = 0x800;
        c->membase[1] = second;
        c->memlen[1] = 0x1000;
    }
    return CR_SUCCESS;
}

static u32 node_problem, status_fails;
u32 __cdecl cm_get_devnode_status(u32 *status, u32 *problem, u32 dn, u32 flags)
{
    (void)flags;
    *status = dn == 106 && node_problem ? 0x400 : 0x08;
    *problem = dn == 106 ? node_problem : 0;
    return dn == 106 ? status_fails : CR_SUCCESS;
}
static int again, stops;
void core_pnp_firmware_stop(void) { stops++; }
void core_pnp_firmware_again(void) { again++; }

static const char *node_id, *node_driver, *node_loader;
static int node_count = 1;
static u32 value_type = 1, bad_open, bad_enum, bad_query;     /* the key whose reading fails */
u32 __cdecl vmm_reg_open(u32 key, const char *sub, u32 *out)
{
    char list[64], one[64];
    if (key != 0x80000002UL || !node_id) return 2;
    sprintf(list, "Enum\\ACPI\\%s", node_id);
    sprintf(one, "%s\\1", list);
    if (!strcmp(sub, list)) *out = 1;
    else if (!strncmp(sub, one, strlen(one))) *out = 2;
    else if (!strcmp(sub, "System\\CurrentControlSet\\Services\\Class\\System\\0029")) *out = 3;
    else return 2;
    return *out == bad_open ? 5 : 0;
}
u32 __cdecl vmm_reg_close(u32 key) { (void)key; return 0; }
u32 __cdecl vmm_reg_enum(u32 key, u32 i, char *name, u32 len)
{
    (void)len;
    if (bad_enum && i) return 5;
    if (key != 1 || (int)i >= node_count) return 259;
    sprintf(name, "1%lu", i);
    return 0;
}
u32 __cdecl vmm_reg_query(u32 key, const char *name, u32 *rsv, u32 *type, void *data, u32 *len)
{
    const char *v = key == 2 && !strcmp(name, "Driver") ? node_driver :
                    key == 3 && !strcmp(name, "DevLoader") ? node_loader : NULL;
    (void)rsv; (void)len;
    *type = value_type;
    if (key == bad_query) return 234;
    if (!v) return 2;
    strcpy(data, v);
    return 0;
}

static int firmware = 1, other_firmware, is_static = 1, is_95;
int vxd_boot_load(void) { return is_static || is_95; }
int vxd_deferred_boot(void) { return is_static; }
int acpi_names(const char *const *ids)
{
    int i;
    for (i = 0; ids[i]; i++) ;
    if (i == 10 && !strcmp(ids[0], "AMD0010")) return other_firmware;
    check(i == 9 && !strcmp(ids[0], "80860F41"), "the nine ids of the record");
    return firmware;
}
void kprintf(const char *fmt, ...) { (void)fmt; }
int ksnprintf(char *buf, u32 size, const char *fmt, ...)
{
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = _vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

#include "../vxd/pnpboot.c"

#define W 0xFED81000UL
static int ask(void)
{
    asked = wanted = usable = nranges = doubt = noff = 0;
    memset(given, 0, sizeof(given));
    n_calls = 0;
    return pkg_boot_wanted();
}

int main(void)
{
    struct node *graphics = &tree[3];
    u32 base = graphics->base;
    int i;

    check(!plat_i2c_window(W, 0x1000, 0), "no window before anything was asked");
    firmware = 0;
    check(!ask() && !n_calls && !plat_i2c_window(W, 0x1000, 0), "no such controller: nothing else is read");
    other_firmware = 1;
    check(ask() && !plat_i2c_window(W, 0x1000, 0) && !n_calls, "one of the other ids: the core starts as before, and no more");
    other_firmware = 0;
    firmware = 1;
    check(ask() && plat_i2c_window(W, 0x1000, 0) == 2, "the firmware's window under what the system holds");
    check(ask() && pkg_boot_wanted() && n_calls == 1, "asked once");
    check(!plat_i2c_window(0xC0000000UL, 0x1000, 0) && !plat_i2c_window(0xCFFFF000UL, 0x1000, 0) && plat_i2c_window(0xD0100000UL, 0x1000, 0) &&
          !plat_i2c_window(0xBFFFF000UL, 0x1001, 0) && !plat_i2c_window(0xCFFFFFFFUL, 1, 0), "memory of another device, to the byte");
    graphics->base = 0xF0000000UL;
    graphics->len = 0x10000000UL;
    check(ask() && !plat_i2c_window(W, 0x1000, 0), "a device that Windows placed over the controller, its base far below");
    graphics->base = 0xFED81800UL;
    graphics->len = 0x100;
    check(ask() && !plat_i2c_window(W, 0x1000, 0), "or inside it");
    graphics->base = 0xFFFFFF00UL;
    graphics->len = 0x200;
    check(!ask(), "a range past the end: doubt");
    graphics->base = base;
    graphics->len = 0x10000000UL;

    no_tree = 1;
    check(!ask() && !plat_i2c_window(W, 0x1000, 0), "no device tree: doubt");
    no_tree = 0;
    endless = 1;
    check(!ask(), "a tree without an end: doubt");
    endless = 0;
    tree[1].id = "ROOT\\NET\\0000";
    check(ask() && !plat_i2c_window(W, 0x1000, 0), "a device of the system that is no part of the board counts");
    tree[1].id = "ROOT\\*PNP0C01\\0000";
    node_problem = 9;
    check(ask() && plat_i2c_window(W, 0x1000, 0) == 2, "a device that Windows does not start");
    check(!plat_i2c_off("80860F41", 1) && !plat_i2c_off("", 0), "none is disabled");
    node_problem = 29;
    check(ask() && plat_i2c_window(W, 0x1000, 0) == 2 && !plat_i2c_off("80860F41", 1), "without resources is not disabled");
    node_problem = 22;
    check(ask() && plat_i2c_window(W, 0x1000, 0) == 2 && plat_i2c_off("80860F41", 1) && !plat_i2c_off("80860F41", 2) &&
          !plat_i2c_off("808622C1", 1), "one that is disabled, and the others not");
    check(plat_i2c_off("", 1) && plat_i2c_off("80860F41", 0), "what cannot be compared could be it");
    {
        const char *const saved = tree[6].id;
        tree[6].id = "ACPI\\INT33C2\\00000002";
        check(ask() && plat_i2c_off("INT33C2", 2) && !plat_i2c_off("INT33C2", 1), "as Windows writes it, of the short ids");
        tree[6].id = "ACPI\\80860F41\\00000010";
        check(!ask() && !plat_i2c_window(W, 0x1000, 0), "a number that can be read in two ways: doubt");
        other_firmware = 1;
        check(ask() && !plat_i2c_window(W, 0x1000, 0), "beside one of another id, which is served");
        other_firmware = 0;
        tree[6].id = "ACPI\\80860F41";
        check(!ask(), "no number: doubt");
        tree[6].id = saved;
    }
    node_problem = 0;
    status_fails = CR_FAILURE;
    check(!ask(), "its state cannot be read: doubt");
    status_fails = 0;
    no_config = CR_FAILURE;
    check(!ask(), "a device whose resources cannot be read: doubt");
    no_config = 0x0E;
    check(ask(), "one that has none");
    /* a second controller of the record, which Windows gave memory */
    tree[8].id = "ACPI\\INT33C3\\2";
    tree[8].config = 1;
    tree[8].base = W - 0x800;
    tree[8].len = 0x1000;
    check(ask() && !plat_i2c_window(W, 0x1000, 0) && !plat_i2c_window(W - 0x800, 0x1000, 0), "two that overlap are both left alone");
    tree[8].base = W + 0x10000;
    check(ask() && plat_i2c_window(W + 0x10000, 0x1000, 0) == 2 && !plat_i2c_window(W + 0x10000, 0x1000, 1),
          "a controller's own memory is nobody's power page");
    check(!plat_i2c_window(W + 0x10000, 0x1001, 0), "nor may it need more than Windows gave");
    tree[8].id = "ACPI\\*PNP0A05\\2";
    tree[8].base = W;
    check(ask() && !plat_i2c_window(W, 0x1000, 0), "a container that is no host bridge");
    tree[8].id = "ACPI\\INT33C3X\\2";
    tree[8].base = W;
    check(ask() && !plat_i2c_window(W, 0x1000, 0), "nor is a longer name");
    tree[8].id = "MONITOR\\X\\0";
    tree[8].config = 0;

    node_id = "80860F41";
    check(ask(), "a node without a driver");
    node_driver = "System\\0029";
    node_loader = "PLAT.VXD";
    check(ask(), "a node with this driver");
    node_loader = "plat.vxd";
    check(ask(), "written small");
    node_loader = "*ntkern";
    check(!ask() && !plat_i2c_window(W, 0x1000, 0), "a WDM driver of another maker");
    node_loader = "PLAT.VXD,X.VXD";
    check(!ask(), "more than this one");
    node_loader = NULL;
    check(!ask(), "a driver without a loader");
    node_loader = "PLAT.VXD";
    for (bad_open = 1; bad_open <= 3; bad_open++) check(!ask(), "a key that cannot be opened: doubt");
    bad_open = 0;
    for (bad_query = 2; bad_query <= 3; bad_query++) check(!ask(), "a value that cannot be read: doubt");
    bad_query = 0;
    value_type = 3;
    check(!ask(), "a value that is no text: doubt");
    value_type = 1;
    node_driver = "";
    check(!ask(), "an empty one: doubt");
    node_driver = "System\\0029";
    bad_enum = 1;
    check(!ask(), "a list that cannot be read to its end: doubt");
    bad_enum = 0;
    check(ask(), "all of them read again");
    node_loader = NULL;
    node_driver = "System\\0028";
    check(!ask(), "a driver whose key is not there");
    node_id = "80865AAC";
    check(!ask(), "the last id counts as well");
    node_driver = NULL;
    node_count = 1000;
    check(!ask(), "a list without an end: doubt");

    /* Windows starts one itself: that one alone */
    check(!plat_i2c_window(W, 0x1000, 0), "refused");
    for (i = 0; i < 20; i++) pkg_boot_started(106, tree[6].id);
    usable = 1;
    nranges = 0;
    check(!plat_i2c_window(W + 0x800, 0x1000, 0) && !plat_i2c_window(W, 0x1000, 1) && plat_i2c_window(W + 0x1000, 0x1000, 0) == 2,
          "and no other controller gets into them");
    usable = 0;
    check(plat_i2c_window(W, 0x1000, 0) == 1 && again == 20, "Windows gave its addresses out itself: the core is told");
    check(!plat_i2c_window(W + 0x1000, 0x1000, 0) && !plat_i2c_window(W, 0x1001, 0) && !plat_i2c_window(W - 1, 0x1000, 0) &&
          !plat_i2c_window(W + 0x800, 0x100, 0), "and no other");
    pkg_boot_started(105, "ACPI\\AMDI0010\\1");
    check(!plat_i2c_window(0xD0000000UL, 0x1000, 0), "a start without resources, or of another id, gives nothing");
    check(again == 20, "and tells nobody");
    pkg_boot_stopped(105);
    check(plat_i2c_window(W, 0x1000, 0) == 1 && !stops, "a stop of another one");
    pkg_boot_stopped(106);
    check(!plat_i2c_window(W, 0x1000, 0) && stops == 1, "its own stop takes them back and closes the controller");
    usable = 1;
    nranges = 0;
    check(!plat_i2c_window(W, 0x1000, 0) && !plat_i2c_window(W + 0x800, 0x1000, 0) && plat_i2c_window(W + 0x1000, 0x1000, 0) == 2,
          "and nobody else uses it then");
    usable = 0;
    pkg_boot_stopped(106);
    check(stops == 1, "the removal after it has nothing to do");
    i = again;
    usable = 1;
    pkg_boot_started(108, "ACPI\\INT33C2\\1");
    check(!usable && again == i + 1, "a new one without a window: a doubt, and the open ones are closed");
    asked = 0;
    node_id = NULL;
    check(!pkg_boot_wanted() && !usable && !plat_i2c_window(W, 0x1000, 0), "which the questions after it do not take away");
    doubt = nranges = 0;
    second = W + 0x4000;
    i = again;
    tree[6].config = 0;
    pkg_boot_started(106, tree[6].id);
    check(!plat_i2c_window(W, 0x1000, 0) && again == i + 1, "a start that gives nothing opens nothing");
    tree[6].config = 1;
    pkg_boot_started(106, tree[6].id);
    check(plat_i2c_window(W, 0x1000, 0) == 1 && !plat_i2c_window(second, 0x1000, 0) && again == i + 2,
          "started again: of two ranges the first is its window");
    check(!plat_i2c_window(W, 0x1000, 1), "which is no power page");
    check(pkg_boot_holds(106) && !pkg_boot_holds(105), "held by Windows");
    tree[6].config = 0;
    usable = 1;
    i = again;
    pkg_boot_started(106, tree[6].id);
    check(!plat_i2c_window(W, 0x1000, 0) && !pkg_boot_holds(106) && again == i + 1, "a repeated start that cannot be read takes it back");
    usable = 0;
    tree[6].config = 1;
    small = 1;
    pkg_boot_started(106, tree[6].id);
    check(!plat_i2c_window(W, 0x1000, 0) && plat_i2c_window(second, 0x1000, 0) == 1, "a range below 4 KB is none");
    small = 0;
    pkg_boot_started(106, tree[6].id);
    second = 0;
    pkg_boot_stopped(106);
    check(stops == 2, "a removal without a stop");
    tree[8].id = "ACPI\\INT33C3\\2";
    tree[8].config = 1;
    tree[8].len = 0x1000;
    for (i = 0; i < 40; i++) {
        tree[8].base = 0xA0000000UL + i * 0x10000UL;
        alias = 500 + i;
        pkg_boot_started(alias, tree[8].id);
        pkg_boot_stopped(alias);
    }
    i = again;
    usable = 1;
    pkg_boot_started(900, "ACPI\\INT33C3\\1");
    check(!usable && again == i + 1, "one more than the list holds: a doubt");
    usable = 1;
    check(!plat_i2c_window(W, 0x1000, 0) && !plat_i2c_window(0xA0000000UL, 0x1000, 0), "a full list forgets no stopped one");
    usable = 0;
    alias = 0;
    tree[8].id = "MONITOR\\X\\0";
    tree[8].config = 0;
    is_static = 0;
    pkg_boot_started(106, tree[6].id);
    is_static = 1;
    check(!plat_i2c_window(W, 0x1000, 0), "nothing is kept in a load that is not static");
    is_static = 0;
    check(plat_i2c_window(W, 0x1000, 0) == 1, "there every window is used");
    is_95 = 1;
    check(plat_i2c_window(W, 0x1000, 0) == 2, "on Windows 95 if no BAR lies in it");
    is_95 = 0;
    i = firmware;
    firmware = 1;
    check(pkg_boot_named(), "a name");
    firmware = 0;
    check(!pkg_boot_named(), "no name");
    other_firmware = 1;
    check(pkg_boot_named(), "another one");
    other_firmware = 0;
    firmware = i;
    printf("tpnpboot: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
