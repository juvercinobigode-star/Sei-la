/*
 * MiniCraft PSP - clone simples de Minecraft para PSP (homebrew, pspsdk)
 * Mundo voxel gerado proceduralmente, colisao, quebrar/colocar blocos.
 */
#include <pspkernel.h>
#include <psputils.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspgu.h>
#include <pspgum.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>

PSP_MODULE_INFO("MiniCraft", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);

#define BUF_WIDTH  512
#define SCR_WIDTH  480
#define SCR_HEIGHT 272

#define WX 64
#define WY 32
#define WZ 64
#define CS 16
#define CX (WX / CS)
#define CZ (WZ / CS)

typedef struct { unsigned int color; float x, y, z; } Vertex;
typedef struct { Vertex *v; int n; } Chunk;

enum { AIR, GRASS, DIRT, STONE, WOOD, LEAVES, SAND, PLANKS, BRICK, NUM_BLOCKS };

static const unsigned char palette[NUM_BLOCKS][3] = {
    {0, 0, 0}, {98, 170, 60}, {134, 96, 67}, {125, 125, 125}, {102, 81, 49},
    {56, 128, 40}, {219, 207, 142}, {157, 128, 79}, {150, 70, 60}
};

static unsigned char world[WX][WY][WZ];
static Chunk chunks[CX][CZ];
static int g_seed = 12345;
static unsigned int __attribute__((aligned(16))) list[262144];

/* ---------- callbacks de saida (botao HOME) ---------- */
static int exit_callback(int a1, int a2, void *c) { (void)a1; (void)a2; (void)c; sceKernelExitGame(); return 0; }
static int callback_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, NULL);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}
static void setup_callbacks(void) {
    int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, 0);
    if (thid >= 0) sceKernelStartThread(thid, 0, 0);
}

/* ---------- ruido / geracao do mundo ---------- */
static unsigned int hash3(int x, int y, int z) {
    unsigned int h = (unsigned int)(x + g_seed) * 374761393u + (unsigned int)y * 668265263u + (unsigned int)z * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static float rnd2(int x, int z) { return (hash3(x, 0, z) & 0xFFFF) / 65535.0f; }
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static float vnoise(float x, float z) {
    int xi = (int)floorf(x), zi = (int)floorf(z);
    float fx = x - xi, fz = z - zi;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fz = fz * fz * (3.0f - 2.0f * fz);
    return lerpf(lerpf(rnd2(xi, zi), rnd2(xi + 1, zi), fx),
                 lerpf(rnd2(xi, zi + 1), rnd2(xi + 1, zi + 1), fx), fz);
}

static void gen_world(void) {
    static int height[WX][WZ];
    memset(world, 0, sizeof(world));
    for (int x = 0; x < WX; x++)
        for (int z = 0; z < WZ; z++) {
            float n = vnoise(x / 24.0f, z / 24.0f) * 0.6f + vnoise(x / 10.0f, z / 10.0f) * 0.3f + vnoise(x / 4.0f, z / 4.0f) * 0.1f;
            int h = 6 + (int)(n * 14.0f);
            if (h > WY - 10) h = WY - 10;
            height[x][z] = h;
            for (int y = 0; y <= h; y++) {
                int b;
                if (y == h) b = (h <= 9) ? SAND : GRASS;
                else if (y > h - 4) b = DIRT;
                else b = STONE;
                world[x][y][z] = (unsigned char)b;
            }
        }
    for (int x = 3; x < WX - 3; x++)
        for (int z = 3; z < WZ - 3; z++) {
            int h = height[x][z];
            if (world[x][h][z] != GRASS || hash3(x, 1, z) % 60 != 0) continue;
            int th = 4 + (int)(hash3(x, 2, z) % 2);
            for (int y = 1; y <= th; y++) world[x][h + y][z] = WOOD;
            for (int dx = -2; dx <= 2; dx++)
                for (int dz = -2; dz <= 2; dz++)
                    for (int dy = th - 1; dy <= th + 1; dy++) {
                        if (dy == th + 1 && (abs(dx) == 2 || abs(dz) == 2)) continue;
                        if (abs(dx) == 2 && abs(dz) == 2) continue;
                        int px = x + dx, py = h + dy, pz = z + dz;
                        if (px < 0 || px >= WX || pz < 0 || pz >= WZ || py >= WY) continue;
                        if (world[px][py][pz] == AIR) world[px][py][pz] = LEAVES;
                    }
        }
}

/* ---------- malha (mesh) ---------- */
static int solid(int x, int y, int z) {
    if (y >= WY) return 0;
    if (y < 0) return 1;
    if (x < 0 || x >= WX || z < 0 || z >= WZ) return 1;
    return world[x][y][z] != AIR;
}

static const int FD[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
static const int FV[6][4][3] = {
    {{1,0,0},{1,1,0},{1,1,1},{1,0,1}},
    {{0,0,1},{0,1,1},{0,1,0},{0,0,0}},
    {{0,1,1},{1,1,1},{1,1,0},{0,1,0}},
    {{0,0,0},{1,0,0},{1,0,1},{0,0,1}},
    {{1,0,1},{1,1,1},{0,1,1},{0,0,1}},
    {{0,0,0},{0,1,0},{1,1,0},{1,0,0}}
};
static const float FS[6] = {0.8f, 0.8f, 1.0f, 0.5f, 0.65f, 0.65f};

static unsigned int packc(int r, int g, int b, float s) {
    r = (int)(r * s); g = (int)(g * s); b = (int)(b * s);
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return 0xFF000000u | ((unsigned)b << 16) | ((unsigned)g << 8) | (unsigned)r;
}

static int gen_faces(int cx, int cz, Vertex *out) {
    static const int idx[6] = {0, 1, 2, 0, 2, 3};
    int n = 0;
    for (int x = cx * CS; x < (cx + 1) * CS; x++)
        for (int z = cz * CS; z < (cz + 1) * CS; z++)
            for (int y = 0; y < WY; y++) {
                int b = world[x][y][z];
                if (!b) continue;
                for (int f = 0; f < 6; f++) {
                    if (solid(x + FD[f][0], y + FD[f][1], z + FD[f][2])) continue;
                    if (out) {
                        const unsigned char *c = palette[b];
                        if (b == GRASS && f != 2) c = palette[DIRT];
                        float jit = 0.90f + 0.10f * ((hash3(x, y, z + f * 131) & 255) / 255.0f);
                        unsigned int col = packc(c[0], c[1], c[2], FS[f] * jit);
                        for (int k = 0; k < 6; k++) {
                            const int *o = FV[f][idx[k]];
                            out[n + k].color = col;
                            out[n + k].x = (float)(x + o[0]);
                            out[n + k].y = (float)(y + o[1]);
                            out[n + k].z = (float)(z + o[2]);
                        }
                    }
                    n += 6;
                }
            }
    return n;
}

static void build_chunk(int cx, int cz) {
    Chunk *c = &chunks[cx][cz];
    free(c->v);
    c->v = NULL;
    c->n = gen_faces(cx, cz, NULL);
    if (c->n > 0) {
        c->v = (Vertex *)memalign(16, (size_t)c->n * sizeof(Vertex));
        if (!c->v) { c->n = 0; return; }
        gen_faces(cx, cz, c->v);
    }
}
static void build_all(void) {
    for (int cx = 0; cx < CX; cx++)
        for (int cz = 0; cz < CZ; cz++) build_chunk(cx, cz);
    sceKernelDcacheWritebackAll();
}

/* ---------- jogador ---------- */
typedef struct { float x, y, z, vx, vy, vz, yaw, pitch; int onground, fly; } Player;
static Player P;

static int box_hits(float px, float py, float pz) {
    const float hw = 0.3f, h = 1.8f;
    int x0 = (int)floorf(px - hw), x1 = (int)floorf(px + hw);
    int y0 = (int)floorf(py),      y1 = (int)floorf(py + h);
    int z0 = (int)floorf(pz - hw), z1 = (int)floorf(pz + hw);
    for (int x = x0; x <= x1; x++)
        for (int y = y0; y <= y1; y++)
            for (int z = z0; z <= z1; z++)
                if (solid(x, y, z)) return 1;
    return 0;
}

static void spawn(void) {
    int x = WX / 2, z = WZ / 2, y = WY - 1;
    while (y > 0 && !world[x][y][z]) y--;
    P.x = x + 0.5f; P.y = (float)(y + 1) + 0.01f; P.z = z + 0.5f;
    P.vx = P.vy = P.vz = 0; P.yaw = 0; P.pitch = 0; P.onground = 0; P.fly = 0;
}

static void move_player(float dt) {
    float dx = P.vx * dt, dy = P.vy * dt, dz = P.vz * dt;
    P.x += dx; if (box_hits(P.x, P.y, P.z)) { P.x -= dx; }
    P.z += dz; if (box_hits(P.x, P.y, P.z)) { P.z -= dz; }
    P.onground = 0;
    P.y += dy;
    if (box_hits(P.x, P.y, P.z)) {
        P.y -= dy;
        if (dy < 0) P.onground = 1;
        P.vy = 0;
    }
}

/* ---------- raycast / edicao ---------- */
static int raycast(const float *e, const float *d, int *hit, int *prev) {
    int px = (int)floorf(e[0]), py = (int)floorf(e[1]), pz = (int)floorf(e[2]);
    for (float t = 0.0f; t < 6.0f; t += 0.04f) {
        int x = (int)floorf(e[0] + d[0] * t), y = (int)floorf(e[1] + d[1] * t), z = (int)floorf(e[2] + d[2] * t);
        if (x >= 0 && x < WX && y >= 0 && y < WY && z >= 0 && z < WZ && world[x][y][z]) {
            hit[0] = x; hit[1] = y; hit[2] = z;
            prev[0] = px; prev[1] = py; prev[2] = pz;
            return 1;
        }
        px = x; py = y; pz = z;
    }
    return 0;
}

static void rebuild_around(int x, int z) {
    int cx = x / CS, cz = z / CS;
    build_chunk(cx, cz);
    if (x % CS == 0 && cx > 0) build_chunk(cx - 1, cz);
    if (x % CS == CS - 1 && cx < CX - 1) build_chunk(cx + 1, cz);
    if (z % CS == 0 && cz > 0) build_chunk(cx, cz - 1);
    if (z % CS == CS - 1 && cz < CZ - 1) build_chunk(cx, cz + 1);
    sceKernelDcacheWritebackAll();
}

/* ---------- renderizacao ---------- */
static void init_gu(void) {
    sceGuInit();
    sceGuStart(GU_DIRECT, list);
    sceGuDrawBuffer(GU_PSM_8888, (void *)0, BUF_WIDTH);
    sceGuDispBuffer(SCR_WIDTH, SCR_HEIGHT, (void *)0x88000, BUF_WIDTH);
    sceGuDepthBuffer((void *)0x110000, BUF_WIDTH);
    sceGuOffset(2048 - (SCR_WIDTH / 2), 2048 - (SCR_HEIGHT / 2));
    sceGuViewport(2048, 2048, SCR_WIDTH, SCR_HEIGHT);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, SCR_WIDTH, SCR_HEIGHT);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuDisable(GU_CULL_FACE);   /* faces ocultas ja sao descartadas na malha */
    sceGuShadeModel(GU_SMOOTH);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
}

static void rect(Vertex *v, float x0, float y0, float x1, float y1, unsigned int col) {
    v[0].color = col; v[0].x = x0; v[0].y = y0; v[0].z = 0;
    v[1].color = col; v[1].x = x1; v[1].y = y1; v[1].z = 0;
}

static void draw_hud(int sel) {
    Vertex *v = (Vertex *)sceGuGetMemory(sizeof(Vertex) * 2 * 18);
    int n = 0;
    rect(&v[n * 2], 232, 135, 248, 137, 0xFFFFFFFF); n++;
    rect(&v[n * 2], 239, 128, 241, 144, 0xFFFFFFFF); n++;
    for (int i = 0; i < 8; i++) {
        float x = 144.0f + i * 24.0f, y = 246.0f;
        int b = i + 1;
        rect(&v[n * 2], x - 1, y - 1, x + 21, y + 21, (i == sel - 1) ? 0xFFFFFFFF : 0xFF303030); n++;
        rect(&v[n * 2], x + 2, y + 2, x + 18, y + 18, packc(palette[b][0], palette[b][1], palette[b][2], 1.0f)); n++;
    }
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDrawArray(GU_SPRITES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, n * 2, 0, v);
    sceGuEnable(GU_DEPTH_TEST);
}

static void render(int sel) {
    float cp = cosf(P.pitch), sp = sinf(P.pitch);
    float f[3] = { sinf(P.yaw) * cp, sp, -cosf(P.yaw) * cp };
    float e[3] = { P.x, P.y + 1.62f, P.z };
    float rl = sqrtf(f[0] * f[0] + f[2] * f[2]);
    float r[3] = { -f[2] / rl, 0.0f, f[0] / rl };
    float u[3] = { -r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] };

    static ScePspFMatrix4 view;
    float *m = (float *)&view;
    m[0] = r[0]; m[1] = u[0]; m[2]  = -f[0]; m[3]  = 0;
    m[4] = r[1]; m[5] = u[1]; m[6]  = -f[1]; m[7]  = 0;
    m[8] = r[2]; m[9] = u[2]; m[10] = -f[2]; m[11] = 0;
    m[12] = -(r[0]*e[0] + r[1]*e[1] + r[2]*e[2]);
    m[13] = -(u[0]*e[0] + u[1]*e[1] + u[2]*e[2]);
    m[14] =  (f[0]*e[0] + f[1]*e[1] + f[2]*e[2]);
    m[15] = 1;

    sceGuStart(GU_DIRECT, list);
    sceGuClearColor(0xFFEBCE87);
    sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);

    sceGumMatrixMode(GU_PROJECTION);
    sceGumLoadIdentity();
    sceGumPerspective(70.0f, 16.0f / 9.0f, 0.1f, 300.0f);
    sceGumMatrixMode(GU_VIEW);
    sceGumLoadMatrix(&view);
    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();
    sceGumUpdateMatrix();

    for (int cx = 0; cx < CX; cx++)
        for (int cz = 0; cz < CZ; cz++) {
            Chunk *c = &chunks[cx][cz];
            if (c->n <= 0) continue;
            float ccx = cx * CS + CS * 0.5f - e[0], ccy = WY * 0.5f - e[1], ccz = cz * CS + CS * 0.5f - e[2];
            if (ccx * f[0] + ccy * f[1] + ccz * f[2] < -26.0f) continue; /* atras da camera */
            sceGumDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, c->n, 0, c->v);
        }

    draw_hud(sel);
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
}

/* ---------- principal ---------- */
int main(void) {
    setup_callbacks();
    init_gu();
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    gen_world();
    build_all();
    spawn();

    int sel = GRASS + 0;
    unsigned int old = 0;
    int holdR = 0, holdL = 0;
    const float dt = 1.0f / 60.0f;
    SceCtrlData pad;

    while (1) {
        sceCtrlPeekBufferPositive(&pad, 1);
        unsigned int b = pad.Buttons, press = b & ~old;
        old = b;

        /* camera: D-pad */
        if (b & PSP_CTRL_LEFT)  P.yaw -= 2.2f * dt;
        if (b & PSP_CTRL_RIGHT) P.yaw += 2.2f * dt;
        if (b & PSP_CTRL_UP)    P.pitch += 1.6f * dt;
        if (b & PSP_CTRL_DOWN)  P.pitch -= 1.6f * dt;
        if (P.pitch > 1.5f) P.pitch = 1.5f;
        if (P.pitch < -1.5f) P.pitch = -1.5f;

        /* movimento: analogico */
        float ax = (pad.Lx - 128) / 128.0f, ay = -(pad.Ly - 128) / 128.0f;
        if (fabsf(ax) < 0.2f) ax = 0;
        if (fabsf(ay) < 0.2f) ay = 0;
        float speed = P.fly ? 9.0f : 4.3f;
        float fx = sinf(P.yaw), fz = -cosf(P.yaw), rx = cosf(P.yaw), rz = sinf(P.yaw);
        P.vx = (fx * ay + rx * ax) * speed;
        P.vz = (fz * ay + rz * ax) * speed;

        if (press & PSP_CTRL_TRIANGLE) { P.fly = !P.fly; P.vy = 0; }
        if (P.fly) {
            P.vy = ((b & PSP_CTRL_CROSS) ? speed : 0) - ((b & PSP_CTRL_CIRCLE) ? speed : 0);
        } else {
            P.vy -= 28.0f * dt;
            if (P.vy < -30.0f) P.vy = -30.0f;
            if ((b & PSP_CTRL_CROSS) && P.onground) P.vy = 8.5f;
        }
        move_player(dt);
        if (P.y < -10.0f) spawn();

        /* bloco selecionado */
        if (press & PSP_CTRL_SQUARE) sel = (sel % 8) + 1;
        if (!P.fly && (press & PSP_CTRL_CIRCLE)) sel = (sel + 6) % 8 + 1;

        /* quebrar (R) / colocar (L) */
        holdR = (b & PSP_CTRL_RTRIGGER) ? holdR + 1 : 0;
        holdL = (b & PSP_CTRL_LTRIGGER) ? holdL + 1 : 0;
        int doBreak = (holdR == 1) || (holdR > 15 && holdR % 8 == 0);
        int doPlace = (holdL == 1) || (holdL > 15 && holdL % 8 == 0);
        if (doBreak || doPlace) {
            float cp = cosf(P.pitch);
            float d[3] = { sinf(P.yaw) * cp, sinf(P.pitch), -cosf(P.yaw) * cp };
            float e[3] = { P.x, P.y + 1.62f, P.z };
            int hit[3], prev[3];
            if (raycast(e, d, hit, prev)) {
                if (doBreak && hit[1] > 0) {
                    world[hit[0]][hit[1]][hit[2]] = AIR;
                    rebuild_around(hit[0], hit[2]);
                } else if (doPlace) {
                    int x = prev[0], y = prev[1], z = prev[2];
                    if (x >= 0 && x < WX && y >= 0 && y < WY && z >= 0 && z < WZ && world[x][y][z] == AIR) {
                        world[x][y][z] = (unsigned char)sel;
                        if (box_hits(P.x, P.y, P.z)) world[x][y][z] = AIR;
                        else rebuild_around(x, z);
                    }
                }
            }
        }

        /* novo mundo */
        if (press & PSP_CTRL_SELECT) {
            g_seed += 7919;
            gen_world();
            build_all();
            spawn();
        }

        render(sel);
    }
    return 0;
}
