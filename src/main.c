#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

typedef struct { uint8_t r, g, b; } Color;
typedef struct { char ch; uint8_t r, g, b; bool bold; } Cell;

/* Paleta Gruvbox Material Dark */
static const Color BG      = { 0x28, 0x28, 0x28 };
static const Color ASPHALT = { 0x3C, 0x38, 0x36 };
static const Color DARK    = { 0x50, 0x49, 0x45 };
static const Color GRAY    = { 0x92, 0x83, 0x74 };
static const Color SAND    = { 0xA8, 0x99, 0x84 };
static const Color CREAM   = { 0xEB, 0xDB, 0xB2 };
static const Color GREEN   = { 0xA9, 0xB6, 0x65 };
static const Color GREEN_D = { 0x6C, 0x78, 0x2E };
static const Color AQUA    = { 0x89, 0xB4, 0x82 };
static const Color BLUE    = { 0x7D, 0xAE, 0xA3 };
static const Color YELLOW  = { 0xD8, 0xA6, 0x57 };
static const Color ORANGE  = { 0xE7, 0x8A, 0x4E };
static const Color RED     = { 0xEA, 0x69, 0x62 };
static const Color PURPLE  = { 0xD3, 0x86, 0x9B };

enum {
    O_CAR_BLUE = 0,
    O_CAR_YELLOW,
    O_CAR_GREEN,
    O_TRUCK,
    O_OIL,
    O_FUEL
};

typedef struct {
    int type;
    float x; /* offset relativo al borde izquierdo de la carretera (0..road_w-1) */
    float y;
    float speed;
    int w, h;
    bool active;
} Entity;

#define MAX_ENTITIES 16
#define MAX_PROPS 22

enum {
    P_PINE = 0,
    P_AUTUMN,
    P_HOUSE,
    P_LAMP,
    P_SIGN,
    P_ROCK,
    P_BUSH
};

typedef struct {
    int type;
    int side; /* 0 izq, 1 der */
    int lane_off;
    float y;
    int variant;
} Prop;

static volatile sig_atomic_t g_running = 1;
static volatile sig_atomic_t g_resized = 1;
static struct termios g_old_tty;
static bool g_tty_saved = false;

static void handle_sigint(int s) { (void)s; g_running = 0; }
static void handle_sigwinch(int s) { (void)s; g_resized = 1; }
static void restore_tty(void) {
    if (g_tty_saved) { tcsetattr(STDIN_FILENO, TCSADRAIN, &g_old_tty); g_tty_saved = false; }
    const char *seq = "\033[0m\033[?25h\033[?1049l";
    (void)!write(STDOUT_FILENO, seq, strlen(seq));
}
static double rand_d(void) { return (double)rand() / (double)RAND_MAX; }
static void get_term_size(int *cols, int *rows) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        *cols = ws.ws_col; *rows = ws.ws_row;
    } else { *cols = 80; *rows = 24; }
}
static double now_sec(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}
static void put_cell(Cell *fb, int cols, int rows, int x, int y, char ch, Color c, bool bold) {
    if (x < 0 || x >= cols || y < 0 || y >= rows || ch == ' ') return;
    fb[y * cols + x] = (Cell){ ch, c.r, c.g, c.b, bold };
}
static void put_str(Cell *fb, int cols, int rows, int x, int y, const char *s, Color c, bool bold) {
    for (int i = 0; s[i] != '\0'; i++) put_cell(fb, cols, rows, x + i, y, s[i], c, bold);
}
typedef struct { char *data; size_t len, cap; } Buf;
static void buf_append(Buf *b, const char *s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        size_t ncap = b->cap ? b->cap * 2 : 32768;
        while (ncap < b->len + n + 1) ncap *= 2;
        char *p = realloc(b->data, ncap); if (!p) return;
        b->data = p; b->cap = ncap;
    }
    memcpy(b->data + b->len, s, n); b->len += n; b->data[b->len] = '\0';
}

static void draw_car_top(Cell *fb, int cols, int rows, int x, int y, Color body, Color trim, bool is_player) {
    /* Auto vista desde arriba: 4 filas x 5 cols */
    put_str(fb, cols, rows, x, y,     " /\"\\ ", trim, true);
    put_str(fb, cols, rows, x, y + 1, "o[=]o", body, true);
    put_str(fb, cols, rows, x, y + 2, " |#| ", body, is_player);
    put_str(fb, cols, rows, x, y + 3, "o\"_\"o", is_player ? CREAM : GRAY, false);
}

static void draw_truck_top(Cell *fb, int cols, int rows, int x, int y) {
    /* Camión cisterna / carga: 6 filas x 5 cols */
    put_str(fb, cols, rows, x, y,     " .-. ", SAND, true);
    put_str(fb, cols, rows, x, y + 1, "o|#|o", ORANGE, true);
    put_str(fb, cols, rows, x, y + 2, " |#| ", SAND, false);
    put_str(fb, cols, rows, x, y + 3, " |#| ", SAND, false);
    put_str(fb, cols, rows, x, y + 4, "o|#|o", ORANGE, true);
    put_str(fb, cols, rows, x, y + 5, " '-' ", GRAY, false);
}

static void draw_superman(Cell *fb, int cols, int rows, int x, int y, bool wave) {
    /* Superman volando hacia ARRIBA por el lado derecho de la pista */
    put_cell(fb, cols, rows, x + 2, y,     '^', CREAM, true);   /* puño adelante */
    put_cell(fb, cols, rows, x + 2, y + 1, '|', BLUE, true);    /* brazo */
    put_str(fb,  cols, rows, x + 1, y + 2, "(o)", CREAM, true); /* cabeza */
    put_str(fb,  cols, rows, x,     y + 3, "/[S]\\", BLUE, true);
    put_cell(fb, cols, rows, x + 2, y + 3, 'S', YELLOW, true);  /* emblema */
    put_str(fb,  cols, rows, x,     y + 4, wave ? "/////\\" : "\\\\\\\\\\/", RED, true); /* capa ondeando */
    put_str(fb,  cols, rows, x + 1, y + 5, wave ? "| |  " : " | | ", BLUE, false);       /* piernas */
    put_str(fb,  cols, rows, x + 1, y + 6, wave ? ": .  " : " . : ", RED, false);        /* estela */
}

static bool spawn_clear(const Entity *ents, float x, float y, int w, int h) {
    for (int i = 0; i < MAX_ENTITIES; i++) {
        if (!ents[i].active) continue;
        if (x < ents[i].x + ents[i].w + 2.0f && x + w + 2.0f > ents[i].x &&
            y < ents[i].y + ents[i].h + 4.0f && y + h + 4.0f > ents[i].y) {
            return false;
        }
    }
    return true;
}

static void spawn_entity(Entity *ents, int road_w) {
    for (int i = 0; i < MAX_ENTITIES; i++) {
        if (ents[i].active) continue;
        int roll = rand() % 100;
        int type, w = 5, h = 4;
        float spd = 12.0f;
        if (roll < 26)      { type = O_CAR_BLUE;   spd = 13.0f; }
        else if (roll < 48) { type = O_CAR_YELLOW; spd = 16.0f; }
        else if (roll < 64) { type = O_CAR_GREEN;  spd = 11.0f; }
        else if (roll < 78) { type = O_TRUCK;      spd = 8.5f;  h = 6; }
        else if (roll < 90) { type = O_OIL;        spd = 0.0f;  w = 5; h = 2; }
        else                { type = O_FUEL;       spd = 4.0f;  w = 4; h = 2; }

        /* 4 carriles dentro de road_w */
        int lane = rand() % 4;
        int slot_w = (road_w - 4) / 4;
        float sx = 2.0f + (float)(lane * slot_w + (slot_w - w) / 2);
        if (sx < 1.0f) sx = 1.0f;
        if (sx + w >= road_w - 1) sx = (float)(road_w - w - 1);
        float sy = -(float)(h + 1);

        if (!spawn_clear(ents, sx, sy, w, h)) return;

        ents[i] = (Entity){ type, sx, sy, spd, w, h, true };
        return;
    }
}

int main(void) {
    srand((unsigned int)(time(NULL) ^ getpid()));
    struct sigaction sa_i = {0}; sa_i.sa_handler = handle_sigint;
    sigaction(SIGINT, &sa_i, NULL); sigaction(SIGTERM, &sa_i, NULL);
    struct sigaction sa_w = {0}; sa_w.sa_handler = handle_sigwinch;
    sigaction(SIGWINCH, &sa_w, NULL);

    if (tcgetattr(STDIN_FILENO, &g_old_tty) == 0) {
        g_tty_saved = true;
        struct termios raw = g_old_tty;
        raw.c_lflag &= (tcflag_t)~(ICANON | ECHO);
        raw.c_cc[VMIN] = 0; raw.c_cc[VTIME] = 0;
        tcsetattr(STDIN_FILENO, TCSADRAIN, &raw);
    }
    atexit(restore_tty);

    char init_seq[128];
    int init_len = snprintf(init_seq, sizeof(init_seq), "\033[?1049h\033[?25l\033[48;2;%u;%u;%um\033[2J\033[H", BG.r, BG.g, BG.b);
    (void)!write(STDOUT_FILENO, init_seq, (size_t)init_len);

    int cols = 80, rows = 24;
    Cell *fb = NULL, *prev_fb = NULL;
    Entity ents[MAX_ENTITIES];
    Prop props[MAX_PROPS];
    memset(ents, 0, sizeof(ents));

    int road_w = 34;
    int road_x0 = 20;
    float player_x = 14.0f;
    float scroll = 0.0f;
    float road_speed = 26.0f;
    float fuel = 100.0f;
    double distance = 0.0;
    bool paused = false;
    double manual_until = 0.0;

    bool super_active = false;
    float super_y = 0.0f;
    double next_super = now_sec() + 4.5;
    double next_spawn = now_sec() + 0.4;

    double last_time = now_sec(), t_elapsed = 0.0;
    Buf out = {0};

    while (g_running) {
        double now = now_sec();
        double dt = now - last_time; if (dt > 0.1) dt = 0.1;
        last_time = now;

        for (;;) {
            fd_set rfds; FD_ZERO(&rfds); FD_SET(STDIN_FILENO, &rfds);
            struct timeval tv = {0, 0};
            if (select(STDIN_FILENO + 1, &rfds, NULL, NULL, &tv) <= 0) break;
            unsigned char ch = 0;
            if (read(STDIN_FILENO, &ch, 1) <= 0) break;
            if (ch == 'q' || ch == 'Q' || ch == 3) { g_running = 0; break; }
            else if (ch == 27) {
                /* Detectar flechas izquierda/derecha o Esc puro */
                fd_set efds; FD_ZERO(&efds); FD_SET(STDIN_FILENO, &efds);
                struct timeval etv = {0, 10000};
                if (select(STDIN_FILENO + 1, &efds, NULL, NULL, &etv) > 0) {
                    unsigned char seq[2] = {0, 0};
                    if (read(STDIN_FILENO, &seq[0], 1) > 0 && seq[0] == '[' &&
                        read(STDIN_FILENO, &seq[1], 1) > 0) {
                        if (seq[1] == 'D') { player_x -= 3.5f; manual_until = now + 2.5; }
                        else if (seq[1] == 'C') { player_x += 3.5f; manual_until = now + 2.5; }
                    }
                } else {
                    g_running = 0; break;
                }
            } else if (ch == 'a' || ch == 'A' || ch == 'h' || ch == 'H') {
                player_x -= 3.5f; manual_until = now + 2.5;
            } else if (ch == 'd' || ch == 'D' || ch == 'l' || ch == 'L') {
                player_x += 3.5f; manual_until = now + 2.5;
            } else if (ch == ' ' || ch == 'p' || ch == 'P') {
                paused = !paused;
            } else if (ch == 'r' || ch == 'R') {
                g_resized = 1;
            } else if (ch == 's' || ch == 'S') {
                if (!super_active) {
                    super_active = true;
                    super_y = (float)(rows + 2);
                }
            }
        }
        if (!g_running) break;

        if (g_resized) {
            g_resized = 0;
            get_term_size(&cols, &rows);
            free(fb); free(prev_fb);
            size_t total = (size_t)cols * (size_t)rows;
            fb = calloc(total, sizeof(Cell));
            prev_fb = calloc(total, sizeof(Cell));
            for (size_t i = 0; i < total; i++) prev_fb[i].ch = 0;

            road_w = (cols >= 64) ? 34 : (cols >= 44 ? 28 : cols - 8);
            if (road_w < 20) road_w = 20;
            road_x0 = (cols - road_w) / 2;
            player_x = (float)(road_w / 2 - 2);
            memset(ents, 0, sizeof(ents));
            for (int i = 0; i < MAX_PROPS; i++) {
                props[i].side = (i % 2 == 0) ? 0 : 1;
                props[i].type = rand() % 7;
                props[i].lane_off = rand() % 100;
                props[i].variant = rand() % 4;
                props[i].y = (float)(rand_d() * rows);
            }
            char clr[48];
            int clen = snprintf(clr, sizeof(clr), "\033[48;2;%u;%u;%um\033[2J", BG.r, BG.g, BG.b);
            (void)!write(STDOUT_FILENO, clr, (size_t)clen);
        }

        if (!paused && fb && prev_fb) {
            t_elapsed += dt;
            int player_y = rows - 6;
            if (player_y < 4) player_y = 4;

            scroll += road_speed * (float)dt;
            distance += road_speed * dt * 0.08;
            fuel -= (float)(dt * 2.2);
            if (fuel < 18.0f) fuel = 100.0f; /* nunca muere el salvapantallas */

            /* Spawn tráfico y obstáculos */
            if (now >= next_spawn) {
                spawn_entity(ents, road_w);
                next_spawn = now + 0.38 + rand_d() * 0.42;
            }

            /* Props laterales pasando rápido hacia abajo */
            for (int i = 0; i < MAX_PROPS; i++) {
                props[i].y += road_speed * (float)dt;
                if (props[i].y >= rows + 4) {
                    props[i].y = -5.0f;
                    props[i].side = rand() % 2;
                    props[i].type = rand() % 7;
                    props[i].lane_off = rand() % 100;
                    props[i].variant = rand() % 4;
                }
            }

            /* Actualizar obstáculos */
            for (int i = 0; i < MAX_ENTITIES; i++) {
                Entity *e = &ents[i];
                if (!e->active) continue;
                e->y += (road_speed - e->speed) * (float)dt;
                /* Recoger bidón de gasolina */
                if (e->type == O_FUEL &&
                    e->y + e->h >= player_y && e->y <= player_y + 4 &&
                    e->x < player_x + 5.0f && e->x + e->w > player_x) {
                    fuel = 100.0f;
                    e->active = false;
                    continue;
                }
                if (e->y > rows + 2) e->active = false;
            }

            /* Piloto automático (esquiva obstáculos y busca bidones FUEL) */
            if (now >= manual_until) {
                float best_x = player_x;
                float best_score = -1e9f;
                int slot_w = (road_w - 4) / 4;
                for (int lane = 0; lane < 4; lane++) {
                    float cx = 2.0f + (float)(lane * slot_w + (slot_w - 5) / 2);
                    float score = -fabsf(cx - player_x) * 0.4f;
                    for (int i = 0; i < MAX_ENTITIES; i++) {
                        Entity *e = &ents[i];
                        if (!e->active) continue;
                        if (e->y + e->h < player_y - 16 || e->y > player_y + 5) continue;
                        bool overlap_x = (cx < e->x + e->w + 1.5f && cx + 5.5f > e->x);
                        if (!overlap_x) continue;
                        if (e->type == O_FUEL) {
                            score += 40.0f;
                        } else {
                            float dist = (float)(player_y - (e->y + e->h));
                            if (dist < 0.0f) dist = 0.0f;
                            score -= (220.0f - dist * 8.0f);
                        }
                    }
                    if (score > best_score) {
                        best_score = score;
                        best_x = cx;
                    }
                }
                float diff = best_x - player_x;
                float step = 28.0f * (float)dt;
                if (fabsf(diff) <= step) player_x = best_x;
                else player_x += (diff > 0 ? step : -step);
            }

            if (player_x < 1.0f) player_x = 1.0f;
            if (player_x > road_w - 6) player_x = (float)(road_w - 6);

            /* Superman easter egg volando a la derecha */
            if (!super_active && now >= next_super) {
                super_active = true;
                super_y = (float)(rows + 2);
                next_super = now + 9.0 + rand_d() * 7.0;
            }
            if (super_active) {
                super_y -= 20.0f * (float)dt;
                if (super_y < -8.0f) super_active = false;
            }

            for (int i = 0; i < cols * rows; i++) fb[i] = (Cell){ ' ', BG.r, BG.g, BG.b, false };

            /* 1. Césped y árboles laterales */
            int iscroll = (int)scroll;
            for (int y = 0; y < rows; y++) {
                /* Textura de césped moviéndose */
                if (((y - iscroll) & 3) == 0) {
                    if (road_x0 > 3) put_cell(fb, cols, rows, 2 + ((y * 7) % (road_x0 - 3 > 0 ? road_x0 - 3 : 1)), y, '.', GREEN_D, false);
                    int rx_start = road_x0 + road_w + 2;
                    if (cols - rx_start > 3) put_cell(fb, cols, rows, rx_start + ((y * 11) % (cols - rx_start - 1)), y, '.', GREEN_D, false);
                }
                /* Bordes estilo Road Fighter (rojo/crema alternando) */
                bool stripe = (((y - iscroll) / 2) & 1) == 0;
                Color bc = stripe ? RED : CREAM;
                put_cell(fb, cols, rows, road_x0, y, '#', bc, stripe);
                put_cell(fb, cols, rows, road_x0 + road_w - 1, y, '#', bc, stripe);

                /* Líneas discontinuas de carril */
                if (((y - iscroll) & 5) < 3) {
                    int slot_w = (road_w - 4) / 4;
                    for (int l = 1; l < 4; l++) {
                        int lx = road_x0 + 2 + l * slot_w;
                        put_cell(fb, cols, rows, lx, y, '|', (l == 2) ? YELLOW : DARK, false);
                    }
                }
                /* Detalle de asfalto */
                if (((y - iscroll + 3) % 7) == 0) {
                    put_cell(fb, cols, rows, road_x0 + 4 + ((y * 5) % (road_w - 8)), y, '.', ASPHALT, false);
                }
            }

            static const char *sign_txt[4] = { "GAS", "NES", "80K", "PIT" };
            for (int i = 0; i < MAX_PROPS; i++) {
                Prop *pr = &props[i];
                int ty = (int)pr->y;
                int pw = (pr->type == P_HOUSE) ? 7 : ((pr->type == P_SIGN) ? 5 : 4);
                int tx;
                if (pr->side == 0) {
                    int min_x = (road_x0 >= 15) ? 12 : 1;
                    int avail = road_x0 - min_x - pw - 1;
                    if (avail < 1) continue;
                    tx = min_x + (pr->lane_off % avail);
                } else {
                    int start_x = road_x0 + road_w + (super_active ? 9 : 2);
                    int avail = cols - start_x - pw - 1;
                    if (avail < 1) continue;
                    tx = start_x + (pr->lane_off % avail);
                }

                switch (pr->type) {
                    case P_PINE:
                        put_str(fb, cols, rows, tx, ty,     "^^^", GREEN, false);
                        put_str(fb, cols, rows, tx, ty + 1, "/|\\", GREEN_D, false);
                        put_cell(fb, cols, rows, tx + 1, ty + 2, '|', SAND, false);
                        break;
                    case P_AUTUMN: {
                        Color lc = (pr->variant == 0) ? ORANGE : ((pr->variant == 1) ? YELLOW : RED);
                        put_str(fb, cols, rows, tx, ty,     "@@@", lc, true);
                        put_str(fb, cols, rows, tx, ty + 1, "###", (pr->variant == 2) ? ORANGE : lc, false);
                        put_cell(fb, cols, rows, tx + 1, ty + 2, '|', SAND, false);
                        break;
                    }
                    case P_HOUSE:
                        put_str(fb, cols, rows, tx, ty,     " /---\\ ", RED, true);
                        put_str(fb, cols, rows, tx, ty + 1, "| [.] |", CREAM, false);
                        put_cell(fb, cols, rows, tx + 3, ty + 1, '.', YELLOW, true);
                        put_str(fb, cols, rows, tx, ty + 2, "|__|__|", SAND, false);
                        break;
                    case P_LAMP:
                        put_cell(fb, cols, rows, tx + 1, ty,     'o', CREAM, true);
                        put_cell(fb, cols, rows, tx + 1, ty + 1, '|', GRAY, false);
                        put_cell(fb, cols, rows, tx,     ty + 1, '.', YELLOW, false);
                        put_cell(fb, cols, rows, tx + 2, ty + 1, '.', YELLOW, false);
                        put_cell(fb, cols, rows, tx + 1, ty + 2, '|', GRAY, false);
                        break;
                    case P_SIGN: {
                        Color sc = (pr->variant == 0) ? YELLOW : ((pr->variant == 1) ? AQUA : ((pr->variant == 2) ? BLUE : ORANGE));
                        put_str(fb, cols, rows, tx, ty,     "[   ]", sc, true);
                        put_str(fb, cols, rows, tx + 1, ty, sign_txt[pr->variant], CREAM, true);
                        put_cell(fb, cols, rows, tx + 2, ty + 1, '|', GRAY, false);
                        break;
                    }
                    case P_ROCK:
                        put_str(fb, cols, rows, tx, ty,     " __ ", GRAY, false);
                        put_str(fb, cols, rows, tx, ty + 1, "/##\\", (pr->variant % 2 == 0) ? SAND : GRAY, false);
                        break;
                    default: /* P_BUSH */
                        put_str(fb, cols, rows, tx, ty,     "(*)", (pr->variant % 2 == 0) ? AQUA : GREEN, false);
                        put_cell(fb, cols, rows, tx + 1, ty, (pr->variant == 0) ? 'o' : '*', (pr->variant == 0) ? RED : YELLOW, true);
                        break;
                }
            }

            /* 2. Entidades (autos, camiones, aceite, gasolina) */
            for (int i = 0; i < MAX_ENTITIES; i++) {
                Entity *e = &ents[i];
                if (!e->active) continue;
                int ex = road_x0 + (int)e->x;
                int ey = (int)e->y;
                if (e->type == O_CAR_BLUE) draw_car_top(fb, cols, rows, ex, ey, BLUE, AQUA, false);
                else if (e->type == O_CAR_YELLOW) draw_car_top(fb, cols, rows, ex, ey, YELLOW, CREAM, false);
                else if (e->type == O_CAR_GREEN) draw_car_top(fb, cols, rows, ex, ey, GREEN, CREAM, false);
                else if (e->type == O_TRUCK) draw_truck_top(fb, cols, rows, ex, ey);
                else if (e->type == O_OIL) {
                    put_str(fb, cols, rows, ex, ey,     "#####", PURPLE, false);
                    put_str(fb, cols, rows, ex, ey + 1, " ~~~ ", DARK, false);
                } else if (e->type == O_FUEL) {
                    bool blink = ((int)(t_elapsed * 6.0) % 2) == 0;
                    put_str(fb, cols, rows, ex, ey,     "[F!]", blink ? CREAM : YELLOW, true);
                    put_str(fb, cols, rows, ex, ey + 1, "|__|", RED, true);
                }
            }

            /* 3. Auto del jugador (rojo Road Fighter) */
            draw_car_top(fb, cols, rows, road_x0 + (int)player_x, player_y, RED, CREAM, true);

            /* 4. ¡Superman volando al lado derecho de la carretera! */
            if (super_active && road_x0 + road_w + 8 < cols) {
                bool wave = ((int)(t_elapsed * 10.0) % 2) == 0;
                draw_superman(fb, cols, rows, road_x0 + road_w + 2, (int)super_y, wave);
            }

            /* 5. HUD minimalista estilo NES en el margen izquierdo */
            if (road_x0 >= 15) {
                char buf_txt[32];
                int spd_kmh = (int)(road_speed * 8.5 + sin(t_elapsed * 3.0) * 6.0);
                put_str(fb, cols, rows, 2, 2, "ROAD FIG.", RED, true);
                snprintf(buf_txt, sizeof(buf_txt), "%3d KM/H", spd_kmh);
                put_str(fb, cols, rows, 2, 4, buf_txt, CREAM, true);
                snprintf(buf_txt, sizeof(buf_txt), "DIST %4d", (int)distance);
                put_str(fb, cols, rows, 2, 6, buf_txt, AQUA, false);
                put_str(fb, cols, rows, 2, 8, "FUEL", YELLOW, true);
                int bars = (int)(fuel / 12.5f);
                if (bars > 8) bars = 8;
                for (int b = 0; b < 8; b++) {
                    Color fc = (b < 2) ? RED : ((b < 5) ? YELLOW : GREEN);
                    put_cell(fb, cols, rows, 2 + b, 9, (b < bars) ? '#' : '.', (b < bars) ? fc : DARK, b < bars);
                }
                if (super_active) {
                    put_str(fb, cols, rows, 2, 12, "SUPERMAN!", YELLOW, true);
                }
                put_str(fb, cols, rows, 2, rows - 3, "a/d mover", GRAY, false);
                put_str(fb, cols, rows, 2, rows - 2, "s super", GRAY, false);
            }

            /* Render incremental */
            out.len = 0; char tmp[64];
            int lr = -1, lg = -1, lb = -1, lbold = -1;
            int nbg = snprintf(tmp, sizeof(tmp), "\033[48;2;%u;%u;%um", BG.r, BG.g, BG.b);
            buf_append(&out, tmp, (size_t)nbg);
            for (int y = 0; y < rows; y++) {
                for (int x = 0; x < cols; x++) {
                    int idx = y * cols + x;
                    Cell *c = &fb[idx], *p = &prev_fb[idx];
                    if (c->ch == p->ch && c->r == p->r && c->g == p->g && c->b == p->b && c->bold == p->bold) continue;
                    int n = snprintf(tmp, sizeof(tmp), "\033[%d;%dH", y + 1, x + 1);
                    buf_append(&out, tmp, (size_t)n);
                    if (c->r != lr || c->g != lg || c->b != lb || (int)c->bold != lbold) {
                        n = snprintf(tmp, sizeof(tmp), "\033[%d;38;2;%u;%u;%um", c->bold ? 1 : 0, c->r, c->g, c->b);
                        buf_append(&out, tmp, (size_t)n);
                        lr = c->r; lg = c->g; lb = c->b; lbold = (int)c->bold;
                    }
                    buf_append(&out, &c->ch, 1); *p = *c;
                }
            }
            if (out.len > (size_t)nbg) (void)!write(STDOUT_FILENO, out.data, out.len);
        }
        struct timespec ts = { 0, 33000000L }; /* ~30 FPS */
        nanosleep(&ts, NULL);
    }
    free(fb); free(prev_fb); free(out.data);
    return 0;
}
