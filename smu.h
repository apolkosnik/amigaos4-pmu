/* The SMU of a Power Mac G5 (PowerMac11,2): one command block in memory, a
 * register for its address and a doorbell. Learned from the behaviour of the
 * machine's own Open Firmware driver. The four SMU_ macros at the top are
 * the hardware; test/smutest.c replaces them. */
#ifndef SMU_H
#define SMU_H

#define SMU_FAN       0x4a
#define SMU_POWER     0xaa
#define SMU_I2C       0x9a
#define SMU_SWITCHES  0xdc

enum { SMU_OK, SMU_BUSY, SMU_TIMEOUT, SMU_REFUSED };

struct smu_fan {
    uint8 id, location;
    int now, set, min, max, unmanaged;      /* rpm, -1 = not known */
};

/* data out, reply in; *length: in both directions (reply at most 32 bytes) */
static int smu_do(uint8 *block, uint8 command, const uint8 *data, int n, uint8 *reply, int *length)
{
    int i, len;

    if (!SMU_READY())
        return SMU_BUSY;
    for (i = 0; i < 64; i++)
        block[i] = 0;
    block[0] = command;
    block[1] = (uint8)n;
    for (i = 0; i < n; i++)
        block[2 + i] = data[i];
    if (command == SMU_I2C && n == 1)       /* asking for the result: as the firmware does */
        for (i = 1; i < 9; i++)
            block[2 + i] = 0xff;
    SMU_RING(block);
    if (!SMU_WAIT(block))
        return SMU_TIMEOUT;
    len = block[1];
    if (block[0] != (uint8)~command)
        return SMU_REFUSED;
    if (length) {
        *length = len > 32 ? 32 : len;
        for (i = 0; reply && i < 32; i++)
            reply[i] = i < len ? block[2 + i] : 0;
    }
    return SMU_OK;
}

/* why the machine went off last; the light on the front. Both as the firmware does it. */
#define SMU_EVENTS    0x8f
#define SMU_MISC      0xee
static int smu_cause(uint8 *block, int *cause)
{
    uint8 r[32], ask = 7;
    int len = 0, e = smu_do(block, SMU_EVENTS, &ask, 1, r, &len);

    if (!e && len < 1)
        e = SMU_REFUSED;
    if (!e)
        *cause = r[0];
    return e;
}
/* What switches the machine on: 16 bits, read with 00, set with 01, cleared with 02,
 * by the numbering of the G4s' PMU. The firmware does not use these three; the real G5
 * answers 00 with two bytes. */
#define SMU_AC_RETURNS 0x0002
static int smu_events(uint8 *block, int *events)
{
    uint8 r[32], ask = 0;
    int len = 0, e = smu_do(block, SMU_EVENTS, &ask, 1, r, &len);

    if (!e && len != 2)
        e = SMU_REFUSED;
    if (!e)
        *events = r[0] << 8 | r[1];
    return e;
}
static int smu_autoboot(uint8 *block, int on, int *events)
{
    uint8 c[3] = { (uint8)(on ? 1 : 2), 0, SMU_AC_RETURNS };
    int e = smu_events(block, events);

    if (e || !(*events & SMU_AC_RETURNS) == !on)
        return e;
    if ((e = smu_do(block, SMU_EVENTS, c, 3, 0, 0)))
        return e;
    if (!(e = smu_events(block, events)) && !(*events & SMU_AC_RETURNS) != !on)
        e = SMU_REFUSED;
    return e;
}
static int smu_light(uint8 *block, int on)
{
    uint8 c[3] = { 4, 0, (uint8)(on != 0) };

    return smu_do(block, SMU_MISC, c, 3, 0, 0);
}

static int smu_word(const uint8 *p) { return p[0] << 8 | p[1]; }
static int smu_word_le(const uint8 *p) { return p[1] << 8 | p[0]; }     /* only in the fans' descriptions */

/* the fans the SMU describes itself (command 4a 33), else the six of the
 * older commands 4a 01 (speed) and 4a 02 (set speed). Returns their number. */
static __attribute__((unused)) int smu_fans(uint8 *block, struct smu_fan *f, int max, int *error)
{
    uint8 r[32], c[2] = { 0x33, 0 };
    int n = 0, len, e, i, k;

    for (k = 0; k < 32 && n < max; k++) {
        e = smu_do(block, SMU_FAN, c, 2, r, &len);
        if (e == SMU_BUSY || e == SMU_TIMEOUT) {
            *error = e;
            return n;
        }
        if (e || len < 10 || r[2] == 0xff)
            break;
        c[1] = r[1];                        /* the next one to ask for */
        f[n].id = r[2]; f[n].location = r[3];
        f[n].min = smu_word_le(r + 4); f[n].max = smu_word_le(r + 6); f[n].unmanaged = smu_word_le(r + 8);
        f[n].now = f[n].set = -1;
        for (i = 0; i < n && f[i].id != f[n].id; i++)
            ;
        if (i < n)                          /* round again */
            break;
        n++;
    }
    for (i = 0; i < n; i++) {
        uint8 q[2];

        q[1] = f[i].id;
        q[0] = 0x31;
        if (!(e = smu_do(block, SMU_FAN, q, 2, r, &len)) && len >= 2)
            f[i].now = smu_word(r);
        q[0] = 0x32;
        if (!e && !(e = smu_do(block, SMU_FAN, q, 2, r, &len)) && len >= 2)
            f[i].set = smu_word(r);
        if (e == SMU_BUSY || e == SMU_TIMEOUT) {
            *error = e;
            return n;
        }
    }
    if (n) {
        *error = SMU_OK;
        return n;
    }
    c[0] = 1;
    e = smu_do(block, SMU_FAN, c, 1, r, &len);
    if (!e && len >= 3) {
        for (i = 0; i < 6 && n < max; i++)
            if (r[0] & 1 << i && 1 + 2 * i + 2 <= len) {
                f[n].id = i; f[n].location = 0xff;
                f[n].now = smu_word(r + 1 + 2 * i);
                f[n].set = f[n].min = f[n].max = f[n].unmanaged = -1;
                n++;
            }
        c[0] = 2;
        if (!smu_do(block, SMU_FAN, c, 1, r, &len))
            for (i = 0; i < n; i++)
                if (r[0] & 1 << f[i].id && 1 + 2 * f[i].id + 2 <= len)
                    f[i].set = smu_word(r + 1 + 2 * f[i].id);
    }
    *error = e;
    return n;
}

/* sets a fan's speed and reads it back; SMU_REFUSED if it did not stick */
static __attribute__((unused)) int smu_set_fan(uint8 *block, int id, int rpm)
{
    uint8 c[4], q[2], r[32];
    int e, len = 0;

    c[0] = 0x30; c[1] = (uint8)id; c[2] = (uint8)(rpm >> 8); c[3] = (uint8)rpm;
    if ((e = smu_do(block, SMU_FAN, c, 4, r, &len)))
        return e;
    q[0] = 0x32; q[1] = (uint8)id;
    if ((e = smu_do(block, SMU_FAN, q, 2, r, &len)))
        return e;
    return len >= 2 && smu_word(r) == rpm ? SMU_OK : SMU_REFUSED;
}

/* n bytes from register reg of a chip on one of the SMU's I2C buses */
static __attribute__((unused)) int smu_i2c_read(uint8 *block, int bus, uint8 address, uint8 reg, uint8 *data, int n)
{
    uint8 c[9] = { 0 }, r[32], zero = 0;
    int e, len, i, tries;

    c[0] = (uint8)bus; c[1] = 2; c[2] = address; c[3] = 1; c[4] = reg; c[7] = address | 1; c[8] = (uint8)n;
    if ((e = smu_do(block, SMU_I2C, c, 9, r, &len)))
        return e;
    for (tries = 0; tries < 50; tries++) {
        if ((e = smu_do(block, SMU_I2C, &zero, 1, r, &len)))
            return e;
        if (r[0] != 0xfe && r[0] != 0xfc)   /* fe, fc: still working */
            break;
        SMU_PAUSE();
    }
    if (r[0] > 1 || len < 1 + n)
        return SMU_REFUSED;
    for (i = 0; i < n; i++)
        data[i] = r[1 + i];
    return SMU_OK;
}

/* the switches: bit 5 = too hot, bit 0 = air deflector */
static __attribute__((unused)) int smu_switches(uint8 *block, int *bits)
{
    uint8 r[32], zero = 0;
    int e, len = 0;

    e = smu_do(block, SMU_SWITCHES, &zero, 1, r, &len);
    *bits = r[0];
    return e ? e : len ? SMU_OK : SMU_REFUSED;
}

static __attribute__((unused)) int smu_power(uint8 *block, int off)
{
    return off ? smu_do(block, SMU_POWER, (const uint8 *)"SHUTDOWN", 9, 0, 0) :
        smu_do(block, SMU_POWER, (const uint8 *)"RESTART", 8, 0, 0);
}
#endif
