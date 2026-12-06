#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <libpad.h>
#include <gsKit.h>
#include <dmaKit.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAX_WALLS 24
#define MAX_PROJECTILES 32

typedef struct {
    float x, y, z;
} Vec3;

typedef struct {
    Vec3 min;
    Vec3 max;
    u64 color;
} Box;

typedef struct {
    Vec3 pos;
    Vec3 vel;
    int active;
    int life;
} Projectile;

typedef enum {
    WEP_CARBINE = 0,
    WEP_SMG = 1,
    WEP_SHOTGUN = 2
} WeaponType;

typedef struct {
    Vec3 pos;
    float yaw;
    float pitch;
    WeaponType weapon;
    int ammo[3];
    int mag[3];
    int fire_cooldown;
    int recoil_kick;
    int health;
} Player;

static Player player;
static Box arena[MAX_WALLS];
static int num_walls = 0;
static Projectile bolts[MAX_PROJECTILES];
static char padBuf[256] __attribute__((aligned(64)));

static void add_box(float x1, float y1, float z1, float x2, float y2, float z2, u64 col)
{
    if (num_walls >= MAX_WALLS)
        return;
    arena[num_walls].min.x = (x1 < x2) ? x1 : x2;
    arena[num_walls].min.y = (y1 < y2) ? y1 : y2;
    arena[num_walls].min.z = (z1 < z2) ? z1 : z2;
    arena[num_walls].max.x = (x1 > x2) ? x1 : x2;
    arena[num_walls].max.y = (y1 > y2) ? y1 : y2;
    arena[num_walls].max.z = (z1 > z2) ? z1 : z2;
    arena[num_walls].color = col;
    num_walls++;
}

static void build_arena(void)
{
    u64 floor_col = GS_SETREG_RGBAQ(0x36, 0x3A, 0x36, 0x80, 0x00);
    u64 wall_col  = GS_SETREG_RGBAQ(0x52, 0x56, 0x50, 0x80, 0x00);
    u64 cover_col = GS_SETREG_RGBAQ(0x6B, 0x5A, 0x42, 0x80, 0x00);
    u64 low_col   = GS_SETREG_RGBAQ(0x45, 0x49, 0x44, 0x80, 0x00);

    num_walls = 0;

    // Piso base
    add_box(-40.0f, -1.0f, -40.0f, 40.0f, 0.0f, 40.0f, floor_col);

    // Muros perimetrales
    add_box(-40.0f, 0.0f, -40.0f, 40.0f, 8.0f, -38.5f, wall_col);
    add_box(-40.0f, 0.0f, 38.5f,  40.0f, 8.0f, 40.0f,  wall_col);
    add_box(-40.0f, 0.0f, -40.0f, -38.5f, 8.0f, 40.0f, wall_col);
    add_box(38.5f,  0.0f, -40.0f, 40.0f, 8.0f, 40.0f,  wall_col);

    // Pasillos y bloques centrales de cobertura
    add_box(-14.0f, 0.0f, -12.0f, -8.0f, 4.5f, -7.0f,  wall_col);
    add_box(8.0f,   0.0f, -12.0f, 14.0f, 4.5f, -7.0f,  wall_col);
    add_box(-14.0f, 0.0f, 7.0f,   -8.0f, 4.5f, 12.0f,  wall_col);
    add_box(8.0f,   0.0f, 7.0f,   14.0f, 4.5f, 12.0f,  wall_col);

    // Cajas y parapetos bajos
    add_box(-3.0f,  0.0f, -4.0f,  3.0f,  1.6f, -1.5f,  cover_col);
    add_box(-3.0f,  0.0f, 1.5f,   3.0f,  1.6f, 4.0f,   cover_col);
    add_box(-22.0f, 0.0f, -2.0f,  -18.5f, 2.2f, 2.0f,  low_col);
    add_box(18.5f,  0.0f, -2.0f,  22.0f, 2.2f, 2.0f,   low_col);
    add_box(-2.5f,  0.0f, -24.0f, 2.5f,  3.2f, -20.0f, low_col);
    add_box(-2.5f,  0.0f, 20.0f,  2.5f,  3.2f, 24.0f,  low_col);
}

static void init_player(void)
{
    player.pos.x = 0.0f;
    player.pos.y = 2.2f;
    player.pos.z = 28.0f;
    player.yaw = 0.0f;
    player.pitch = 0.0f;
    player.weapon = WEP_CARBINE;

    player.mag[WEP_CARBINE] = 30;
    player.ammo[WEP_CARBINE] = 150;

    player.mag[WEP_SMG] = 40;
    player.ammo[WEP_SMG] = 200;

    player.mag[WEP_SHOTGUN] = 8;
    player.ammo[WEP_SHOTGUN] = 48;

    player.fire_cooldown = 0;
    player.recoil_kick = 0;
    player.health = 100;
}

static int hits_box(float x, float y, float z, float radius, const Box *b)
{
    if (x + radius < b->min.x || x - radius > b->max.x)
        return 0;
    if (y + radius < b->min.y || y - radius > b->max.y)
        return 0;
    if (z + radius < b->min.z || z - radius > b->max.z)
        return 0;
    return 1;
}

static int collides_world(float x, float y, float z, float radius)
{
    int i;
    for (i = 0; i < num_walls; i++) {
        if (hits_box(x, y, z, radius, &arena[i]))
            return 1;
    }
    return 0;
}

static void spawn_projectile(Vec3 origin, Vec3 dir, float speed, int life)
{
    int i;
    for (i = 0; i < MAX_PROJECTILES; i++) {
        if (!bolts[i].active) {
            bolts[i].active = 1;
            bolts[i].pos = origin;
            bolts[i].vel.x = dir.x * speed;
            bolts[i].vel.y = dir.y * speed;
            bolts[i].vel.z = dir.z * speed;
            bolts[i].life = life;
            return;
        }
    }
}

static void fire_weapon(void)
{
    WeaponType w = player.weapon;
    int delay = 8;
    int pellets = 1;
    float spread = 0.015f;
    float speed = 2.6f;
    int life = 45;
    int i;

    if (player.fire_cooldown > 0 || player.mag[w] <= 0)
        return;

    if (w == WEP_CARBINE) {
        delay = 7;
        pellets = 1;
        spread = 0.012f;
        speed = 2.8f;
        life = 45;
        player.recoil_kick = 6;
    } else if (w == WEP_SMG) {
        delay = 4;
        pellets = 1;
        spread = 0.035f;
        speed = 2.4f;
        life = 35;
        player.recoil_kick = 4;
    } else if (w == WEP_SHOTGUN) {
        delay = 24;
        pellets = 7;
        spread = 0.09f;
        speed = 2.2f;
        life = 22;
        player.recoil_kick = 14;
    }

    player.mag[w]--;
    player.fire_cooldown = delay;

    float cp = cosf(player.pitch);
    float sp = sinf(player.pitch);
    float cy = cosf(player.yaw);
    float sy = sinf(player.yaw);

    Vec3 fwd;
    fwd.x = sy * cp;
    fwd.y = -sp;
    fwd.z = -cy * cp;

    Vec3 origin = player.pos;
    origin.x += fwd.x * 1.2f;
    origin.y += fwd.y * 1.2f - 0.15f;
    origin.z += fwd.z * 1.2f;

    for (i = 0; i < pellets; i++) {
        float jx = (((float)(rand() % 200) - 100.0f) / 100.0f) * spread;
        float jy = (((float)(rand() % 200) - 100.0f) / 100.0f) * spread;
        float jz = (((float)(rand() % 200) - 100.0f) / 100.0f) * spread;
        Vec3 d;
        d.x = fwd.x + jx;
        d.y = fwd.y + jy;
        d.z = fwd.z + jz;
        float len = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
        if (len > 0.0001f) {
            d.x /= len;
            d.y /= len;
            d.z /= len;
        }
        spawn_projectile(origin, d, speed, life);
    }
}

static void reload_weapon(void)
{
    WeaponType w = player.weapon;
    int cap = (w == WEP_CARBINE) ? 30 : (w == WEP_SMG) ? 40 : 8;
    int need = cap - player.mag[w];

    if (need <= 0 || player.ammo[w] <= 0)
        return;

    if (player.ammo[w] >= need) {
        player.mag[w] += need;
        player.ammo[w] -= need;
    } else {
        player.mag[w] += player.ammo[w];
        player.ammo[w] = 0;
    }
}

static void update_simulation(struct pad_button_status *pad)
{
    float move_spd = 0.24f;
    float turn_spd = 0.045f;
    float fwd_in = 0.0f;
    float str_in = 0.0f;

    if (player.fire_cooldown > 0)
        player.fire_cooldown--;
    if (player.recoil_kick > 0)
        player.recoil_kick--;

    int ly = (int)pad->ljoy_v - 128;
    int lx = (int)pad->ljoy_h - 128;
    int rx = (int)pad->rjoy_h - 128;
    int ry = (int)pad->rjoy_v - 128;

    if (abs(ly) > 24)
        fwd_in += (float)(-ly) / 128.0f;
    if (abs(lx) > 24)
        str_in += (float)(lx) / 128.0f;

    if (!(pad->btns & PAD_UP))
        fwd_in += 1.0f;
    if (!(pad->btns & PAD_DOWN))
        fwd_in -= 1.0f;
    if (!(pad->btns & PAD_LEFT))
        str_in -= 1.0f;
    if (!(pad->btns & PAD_RIGHT))
        str_in += 1.0f;

    if (abs(rx) > 24)
        player.yaw += ((float)rx / 128.0f) * turn_spd;
    if (abs(ry) > 24) {
        player.pitch += ((float)ry / 128.0f) * (turn_spd * 0.75f);
        if (player.pitch > 1.1f)
            player.pitch = 1.1f;
        if (player.pitch < -1.1f)
            player.pitch = -1.1f;
    }

    if (!(pad->btns & PAD_L1))
        player.yaw -= turn_spd;
    if (!(pad->btns & PAD_R1))
        player.yaw += turn_spd;

    float sy = sinf(player.yaw);
    float cy = cosf(player.yaw);

    float dx = (sy * fwd_in + cy * str_in) * move_spd;
    float dz = (-cy * fwd_in + sy * str_in) * move_spd;

    if (!collides_world(player.pos.x + dx, player.pos.y, player.pos.z, 0.75f))
        player.pos.x += dx;
    if (!collides_world(player.pos.x, player.pos.y, player.pos.z + dz, 0.75f))
        player.pos.z += dz;

    if (!(pad->btns & PAD_TRIANGLE)) {
        player.weapon = (WeaponType)((player.weapon + 1) % 3);
        player.fire_cooldown = 12;
    }

    if (!(pad->btns & PAD_SQUARE))
        reload_weapon();

    if (!(pad->btns & PAD_R2) || !(pad->btns & PAD_CROSS))
        fire_weapon();

    int i;
    for (i = 0; i < MAX_PROJECTILES; i++) {
        if (!bolts[i].active)
            continue;
        bolts[i].pos.x += bolts[i].vel.x;
        bolts[i].pos.y += bolts[i].vel.y;
        bolts[i].pos.z += bolts[i].vel.z;
        bolts[i].life--;
        if (bolts[i].life <= 0 || collides_world(bolts[i].pos.x, bolts[i].pos.y, bolts[i].pos.z, 0.1f))
            bolts[i].active = 0;
    }
}

static void transform_point(Vec3 p, float *ox, float *oy, float *oz)
{
    float tx = p.x - player.pos.x;
    float ty = p.y - player.pos.y;
    float tz = p.z - player.pos.z;

    float cy = cosf(-player.yaw);
    float sy = sinf(-player.yaw);
    float x1 = tx * cy - tz * sy;
    float z1 = tx * sy + tz * cy;

    float cp = cosf(-player.pitch);
    float sp = sinf(-player.pitch);
    float y2 = ty * cp - z1 * sp;
    float z2 = ty * sp + z1 * cp;

    *ox = x1;
    *oy = y2;
    *oz = -z2;
}

static int project_point(float vx, float vy, float vz, float *sx, float *sy)
{
    float fov = 320.0f;
    if (vz <= 0.2f)
        return 0;
    *sx = 320.0f + (vx * fov) / vz;
    *sy = 224.0f - (vy * fov) / vz;
    return 1;
}

static void draw_line_3d(GSGLOBAL *gsGlobal, Vec3 a, Vec3 b, u64 col)
{
    float ax, ay, az, bx, by, bz;
    float sx1, sy1, sx2, sy2;
    transform_point(a, &ax, &ay, &az);
    transform_point(b, &bx, &by, &bz);

    if (az <= 0.2f && bz <= 0.2f)
        return;
    if (az <= 0.2f) {
        float t = (0.25f - az) / (bz - az);
        ax += (bx - ax) * t;
        ay += (by - ay) * t;
        az = 0.25f;
    } else if (bz <= 0.2f) {
        float t = (0.25f - bz) / (az - bz);
        bx += (ax - bx) * t;
        by += (ay - by) * t;
        bz = 0.25f;
    }

    if (project_point(ax, ay, az, &sx1, &sy1) && project_point(bx, by, bz, &sx2, &sy2)) {
        gsKit_prim_line(gsGlobal, sx1, sy1, sx2, sy2, 2, col);
    }
}

static void draw_box_wireframe(GSGLOBAL *gsGlobal, const Box *b, u64 col)
{
    Vec3 c[8] = {
        {b->min.x, b->min.y, b->min.z}, {b->max.x, b->min.y, b->min.z},
        {b->max.x, b->max.y, b->min.z}, {b->min.x, b->max.y, b->min.z},
        {b->min.x, b->min.y, b->max.z}, {b->max.x, b->min.y, b->max.z},
        {b->max.x, b->max.y, b->max.z}, {b->min.x, b->max.y, b->max.z}
    };
    int edges[12][2] = {
        {0,1},{1,2},{2,3},{3,0},
        {4,5},{5,6},{6,7},{7,4},
        {0,4},{1,5},{2,6},{3,7}
    };
    int i;
    for (i = 0; i < 12; i++) {
        draw_line_3d(gsGlobal, c[edges[i][0]], c[edges[i][1]], col);
    }
}

static void draw_hud(GSGLOBAL *gsGlobal)
{
    u64 hud_bg   = GS_SETREG_RGBAQ(0x18, 0x1A, 0x18, 0x70, 0x00);
    u64 reticle  = GS_SETREG_RGBAQ(0xE0, 0xE5, 0xD8, 0x90, 0x00);
    u64 bar_ammo = GS_SETREG_RGBAQ(0xD8, 0xA8, 0x38, 0x90, 0x00);
    u64 bar_hp   = GS_SETREG_RGBAQ(0x58, 0xC4, 0x68, 0x90, 0x00);

    int gap = 5 + (player.recoil_kick / 2);
    gsKit_prim_line(gsGlobal, 320 - gap - 8, 224, 320 - gap, 224, 3, reticle);
    gsKit_prim_line(gsGlobal, 320 + gap,     224, 320 + gap + 8, 224, 3, reticle);
    gsKit_prim_line(gsGlobal, 320, 224 - gap - 8, 320, 224 - gap, 3, reticle);
    gsKit_prim_line(gsGlobal, 320, 224 + gap,     320, 224 + gap + 8, 3, reticle);

    gsKit_prim_sprite(gsGlobal, 32, 396, 608, 428, 3, hud_bg);
    gsKit_prim_sprite(gsGlobal, 44, 406, 44 + (player.health * 1.4f), 418, 4, bar_hp);

    int cap = (player.weapon == WEP_CARBINE) ? 30 : (player.weapon == WEP_SMG) ? 40 : 8;
    float ammo_ratio = (cap > 0) ? ((float)player.mag[player.weapon] / (float)cap) : 0.0f;
    gsKit_prim_sprite(gsGlobal, 420, 406, 420 + (ammo_ratio * 170.0f), 418, 4, bar_ammo);

    float kick_y = (float)player.recoil_kick * 1.2f;
    gsKit_prim_sprite(gsGlobal, 450, 310 + kick_y, 575, 342 + kick_y, 3, reticle);
    gsKit_prim_sprite(gsGlobal, 465, 342 + kick_y, 495, 382 + kick_y, 3, reticle);
}

static void load_pad_modules(void)
{
    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:PADMAN", 0, NULL);
}

int main(void)
{
    GSGLOBAL *gsGlobal;
    struct pad_button_status buttons;
    int i;

    SifInitRpc(0);
    load_pad_modules();

    padInit(0);
    padPortOpen(0, 0, padBuf);

    gsGlobal = gsKit_init_global();
    gsGlobal->Mode = GS_MODE_NTSC;
    gsGlobal->Interlace = GS_INTERLACED;
    gsGlobal->Field = GS_FIELD;
    gsGlobal->PSM = GS_PSM_CT24;
    gsGlobal->PSMZ = GS_PSMZ_16S;

    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC,
                D_CTRL_MEM_SPM, D_CTRL_ZERO_ON, 0);
    dmaKit_chan_init(DMA_CHANNEL_GIF);
    gsKit_init_screen(gsGlobal);
    gsKit_mode_switch(gsGlobal, GS_ONESHOT);

    build_arena();
    init_player();
    memset(bolts, 0, sizeof(bolts));

    u64 bg_col   = GS_SETREG_RGBAQ(0x22, 0x26, 0x29, 0x80, 0x00);
    u64 edge_col = GS_SETREG_RGBAQ(0x9A, 0xA4, 0x98, 0x80, 0x00);
    u64 shot_col = GS_SETREG_RGBAQ(0xFF, 0xC8, 0x40, 0x80, 0x00);

    while (1) {
        int state = padGetState(0, 0);
        if (state == PAD_STATE_STABLE || state == PAD_STATE_FINDCTP1) {
            if (padRead(0, 0, &buttons) != 0) {
                update_simulation(&buttons);
            }
        }

        gsKit_clear(gsGlobal, bg_col);

        for (i = 0; i < num_walls; i++) {
            draw_box_wireframe(gsGlobal, &arena[i], edge_col);
        }

        for (i = 0; i < MAX_PROJECTILES; i++) {
            if (bolts[i].active) {
                Vec3 end = {
                    bolts[i].pos.x - bolts[i].vel.x * 1.5f,
                    bolts[i].pos.y - bolts[i].vel.y * 1.5f,
                    bolts[i].pos.z - bolts[i].vel.z * 1.5f
                };
                draw_line_3d(gsGlobal, end, bolts[i].pos, shot_col);
            }
        }

        draw_hud(gsGlobal);
        gsKit_queue_exec(gsGlobal);
        gsKit_sync_flip(gsGlobal);
    }

    return 0;
}
