/* Run an optional host event from an issued logical read. */
static void (*fixture_poll_event)(void);
static int fixture_poll_reserved;
static unsigned fixture_poll_reads;

int i2c_dw_claim(struct i2cbus *bus)
{
    (void)bus;
    if (fixture_poll_reserved) return 0;
    fixture_poll_reserved = 1;
    return 1;
}

void i2c_dw_release(struct i2cbus *bus)
{
    (void)bus;
    fixture_poll_reserved = 0;
}
void i2c_dw_target_xfer(struct i2cbus *bus, u8 address, u8 speed,
                        const u8 *w, u16 wn, u8 *r, u16 rn,
                        const struct i2c_dw_grant *grant, struct i2c_dw_outcome *out)
{
    (void)bus; (void)address; (void)speed; (void)w; (void)wn; (void)r; (void)rn;
    (void)grant;
    out->native = I2C_IF_NOT_READY;
    out->issue = I2C_ISSUE_NONE;
    out->revoked = I2C_REVOKE_NONE;
    out->typed = NULL;
    out->used = 0;
    if (fixture_poll_event && !wn && rn == 1) {
        void (*event)(void) = fixture_poll_event;
        fixture_poll_event = NULL;
        fixture_poll_reads++;
        out->issue = I2C_ISSUE_ISSUED;
        event();
        *r = 0xA5;
        out->native = 0;
        out->used = 1;
    }
}

/* These host lifecycle fixtures have no GPIO resources. */
void acpi_target_gpio(const struct acpi_hidi2c *dev, unsigned route,
                      struct gpio_pin_resource pins[2])
{ (void)dev; (void)route; (void)pins; }
int gpio_grant_prepare(struct gpio_grant *grant, const struct gpio_pin_resource *pin,
                       u32 generation, gpio_grant_live live, void *ctx)
{ (void)grant; (void)pin; (void)generation; (void)live; (void)ctx; return PLAT_I2C_NO_TARGET; }
int gpio_grant_access(const struct gpio_grant *grant, u32 generation, u8 op,
                      u8 *value, gpio_grant_live live, void *ctx)
{ (void)grant; (void)generation; (void)op; (void)value; (void)live; (void)ctx; return PLAT_I2C_NO_TARGET; }
void gpio_grant_drop(struct gpio_grant *grant) { (void)grant; }

static int fixture_h_state(const struct i2c_client *client, PLAT_I2C_TARGET token, int live)
{
    u32 sta = 1;
    u16 used = 1;
    u8 no_bytes = 1;
    int unavailable = PLAT_I2C_NOT_READY;
    int state = i2cif_target_state(client, token);
    int method = i2cif_target_evaluate(client, token, PLAT_I2C_METHOD_STA, &sta);
    int poll = i2cif_target_poll(client, token, PLAT_I2C_POLL_DRAIN, NULL, 0, &used, &no_bytes);
    int late_start = unavailable;
    if (!live)
        late_start = i2cif_target_poll(client, token, PLAT_I2C_POLL_START, NULL, 1, NULL, NULL);
    i2cif_target_attached(client, token);
    return late_start == unavailable && state == (live ? PLAT_I2C_OK : unavailable) &&
           method == (live ? PLAT_I2C_UNSUPPORTED : unavailable) &&
           poll == (live ? PLAT_I2C_IDLE : unavailable) && !sta && !used && !no_bytes;
}
