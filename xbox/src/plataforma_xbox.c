/*
 * plataforma_xbox.c - Camada Xbox 360 (xexkit) do port de Red Ball 4.
 *
 * Liga o nucleo portatil (motor/src/rb4.c) ao console:
 *  - video: apresenta o framebuffer ARGB 1280x720 do motor numa
 *    superficie 1280x720 (v247) que o scaler da GPU amplia para
 *    a saida, full-bleed. A CPU escreve 1:1 (tiles em ordem de
 *    endereco (memoria write-combined), janela inteira escrita a
 *    cada quadro antes do swap. Historico: v1 720p sem caches -> 1080p = ~8 fps;
 *    v2 640x360 + superficie do kernel = fluido mas borrado e com o
 *    fundo do Guide branco (a composicao do XAM sobre a superficie
 *    do kernel 640x480 nao e o caminho testado do xexkit);
 *  - controle: analogico esquerdo/D-pad, A, B, Start, RB, Back+Start sai;
 *  - tempo: time base do console (49,875 MHz) para o timestep fixo;
 *  - arquivos externos em game:/ (mesma estrutura da build 0.1.3.0):
 *    redball4/assets/ (arquivos .argb + manifest.json) e
 *    levels/redball4/world1/level01.json;
 *  - log em game:/redball4.log (build, janela, assets, ms/quadro) e
 *    tela de erro + notificacao se faltar arquivo, em vez de travar.
 *
 * Credito: baseado no repositorio Unity_Red_Ball de Nguyen Khan
 * (WHKnightZ), uso autorizado pelo autor ao Lucas. Port privado.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <malloc.h> /* mallinfo: heap no log (v76) */

#include "rb4.h"
#include "xex_runtime.h"
#include "xex_video.h"
#include "xex_input.h"
#include "xex_audio.h"
#include "rb4_audio.h"

/* ------------------------------------------------------------------ */
/* Log                                                                 */
/* ------------------------------------------------------------------ */

static FILE *g_log;
static uint64_t g_boot_tb;

static void log_open(void)
{
    g_boot_tb = xex_timebase();
    g_log = fopen("game:/redball4.log", "w");
}

static void log_line_raw(const char *msg)
{
    if (g_log) {
        fputs(msg, g_log);
        fputc('\n', g_log);
    }
}

static void log_line(const char *msg)
{
    log_line_raw(msg);
    if (g_log)
        fflush(g_log);
}

/* Linha de etapa com ms desde o inicio, sempre com flush: se o
 * console travar, a ultima linha do log aponta a etapa exata.
 * (Na v4 o log parou no cabecalho: nao havia log entre ele e o
 * "carregado", e o primeiro present so vinha depois da carga
 * inteira -- tela preta sem guia.) */
static void log_stage_format(char *buf, size_t cap, const char *stage)
{
    uint64_t freq = xex_timebase_freq();
    long ms = 0;
    if (freq)
        ms = (long)((xex_timebase() - g_boot_tb) * 1000 / freq);
    snprintf(buf, cap, "[%6ld ms] %s", ms, stage);
}

static void log_stage(const char *stage)
{
    char buf[320];
    log_stage_format(buf, sizeof(buf), stage);
    log_line(buf);
}

/* v155: marcas da carga de fase ficam em RAM e so vao para o
 * pendrive depois de fase-pronta/fase-faltou, num unico flush.
 * v151-v153 travavam na transicao 1->2 com ~12 linhas+flush e
 * heap/mallinfo dentro da carga; v71/v72, que jogavam no
 * console, tinham so etapa fase/fase-pronta. Se travar de novo,
 * o log para em "etapa fase (N/75)": perde-se a sub-etapa, mas
 * elimina-se a escrita no pendrive como variavel do hang. */
#define CARGA_MARCAS_MAX 16
static char g_carga_marcas[CARGA_MARCAS_MAX][224];
static int g_carga_marcas_n;

static void carga_marca_ram(const char *stage, int done, int total)
{
    char etapa[64];
    if (g_carga_marcas_n >= CARGA_MARCAS_MAX)
        return;
    snprintf(etapa, sizeof(etapa), "etapa %s (%d/%d)",
             stage, done, total);
    log_stage_format(g_carga_marcas[g_carga_marcas_n],
                     sizeof(g_carga_marcas[0]), etapa);
    g_carga_marcas_n++;
}

static void carga_marcas_flush(void)
{
    int i;
    for (i = 0; i < g_carga_marcas_n; i++)
        log_line_raw(g_carga_marcas[i]);
    g_carga_marcas_n = 0;
}

/* ------------------------------------------------------------------ */
/* Apresentacao do framebuffer (escala + tiles em ordem de endereco)   */
/* ------------------------------------------------------------------ */

typedef struct {
    int win_w, win_h;
    int dx, dy, dw, dh;      /* destino full-bleed = janela inteira */
    int exact1x;             /* janela = framebuffer (720p) */
    int exact15x;            /* janela = 1,5x o framebuffer (1080p) */
    int *colmap;             /* win_w entradas: coluna de origem (clamp) */
    int *rowmap;             /* win_h entradas: linha de origem (clamp) */
    uint32_t *band;          /* 32 linhas escaladas (win_w cada), cache */
} Presenter;

static Presenter g_pres;

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static int presenter_ensure(int win_w, int win_h)
{
    int i;
    /* v136: falha parcial de malloc nao vira sucesso com
     * colmap/rowmap nulos na chamada seguinte. */
    if (g_pres.win_w == win_w && g_pres.win_h == win_h &&
        g_pres.band && g_pres.colmap && g_pres.rowmap)
        return 0;
    free(g_pres.colmap);
    free(g_pres.rowmap);
    free(g_pres.band);
    memset(&g_pres, 0, sizeof(g_pres));

    g_pres.win_w = win_w;
    g_pres.win_h = win_h;
    g_pres.exact1x = (win_w == RB4_FB_W && win_h == RB4_FB_H);
    g_pres.exact15x = (win_w == RB4_FB_W * 3 / 2 &&
                       win_h == RB4_FB_H * 3 / 2);
    /* Full-bleed em qualquer saida: destino = janela inteira. */
    rb4_present_rect(win_w, win_h, &g_pres.dx, &g_pres.dy,
                     &g_pres.dw, &g_pres.dh);
    if (g_pres.dw <= 0 || g_pres.dh <= 0)
        return -1;

    g_pres.colmap = (int *)malloc((size_t)win_w * sizeof(int));
    g_pres.rowmap = (int *)malloc((size_t)win_h * sizeof(int));
    g_pres.band = (uint32_t *)malloc((size_t)32 * (size_t)win_w *
                                      sizeof(uint32_t));
    if (!g_pres.colmap || !g_pres.rowmap || !g_pres.band) {
        free(g_pres.colmap); free(g_pres.rowmap);
        free(g_pres.band);
        memset(&g_pres, 0, sizeof(g_pres));
        return -1;
    }
    for (i = 0; i < win_w; i++)
        g_pres.colmap[i] = clampi(((i - g_pres.dx) * RB4_FB_W) / g_pres.dw,
                                  0, RB4_FB_W - 1);
    for (i = 0; i < win_h; i++)
        g_pres.rowmap[i] = clampi(((i - g_pres.dy) * RB4_FB_H) / g_pres.dh,
                                  0, RB4_FB_H - 1);
    return 0;
}

/* ARGB do motor -> palavra do front buffer (B<<24|G<<16|R<<8|A):
 * e o byte-swap completo. */
static uint32_t conv_px(uint32_t argb)
{
    return __builtin_bswap32(argb);
}

/* v249 desempenho: par de pixels no front buffer com uma
 * instrucao stdbrx (store de 64 bits com bytes invertidos:
 * stdbrx((b<<32)|a) grava bswap(a) depois bswap(b), igual
 * ao par de conv_px de antes, pixel-identico). */
static void store_pair_swap(volatile uint64_t *dst,
                            uint32_t a, uint32_t b)
{
#if defined(__PPC__) || defined(__ppc__) || defined(__powerpc__)
    uint64_t v = ((uint64_t)b << 32) | (uint64_t)a;
    __asm__ volatile("stdbrx %1,0,%0" ::"r"(dst), "r"(v)
                     : "memory");
#else
    *dst = ((uint64_t)conv_px(a) << 32) | (uint64_t)conv_px(b);
#endif
}

/* v77: pixel escalado direto do framebuffer (modos exatos 1:1 e
 * 1,5x), sem passar pela band de 160 KB: elimina ~7,4 MB/quadro
 * de trafego (band escreve+le) e o thrash de cache da leitura em
 * ordem de tile. Mapeamento identico ao da band: 1,5x = [a,a,b]
 * por par de origem, linha de origem (y*2)/3. */
static uint32_t present_px(const uint32_t *fb, int x, int y)
{
    if (g_pres.exact1x)
        return conv_px(fb[(size_t)y * RB4_FB_W + x]);
    /* v120: volta a aritmetica da v80 (divisao por constante vira
     * multiplicacao/deslocamento). Os mapas da v104 liam 2 ints
     * da memoria por pixel e a apresentacao subiu de ~8,3 ms
     * (logs v84-v91) para 12,6 ms (log v119). Mapeamento igual. */
    return conv_px(fb[(size_t)((y * 2) / 3) * RB4_FB_W +
                      (x / 3) * 2 + (x % 3 == 2 ? 1 : 0)]);
}

static void present_fb(xex_frame f, const uint32_t *fb)
{
    int tiles_x, tiles_y, tx, ty, r;
    if (!fb || !f.pixels || f.window_width <= 0 || f.window_height <= 0 ||
        f.window_width > 4096 || f.window_height > 4096)
        return;
    if (presenter_ensure(f.window_width, f.window_height) != 0)
        return;
    tiles_x = (f.window_width + 31) / 32;
    tiles_y = (f.window_height + 31) / 32;

    for (ty = 0; ty < tiles_y; ty++) {
        int band_y0 = ty * 32;
        int exact = g_pres.exact1x || g_pres.exact15x;
        /* Band so quando necessaria: modo generico ou faixa com
         * tile parcial (borda inferior/lateral). Nos modos exatos
         * o tile inteiro le direto do framebuffer (present_px). */
        /* v120: faixa inferior parcial (720=22*32+16) tambem vai
         * pelo loop de tile nos modos exatos (pares completos);
         * band so no generico, largura parcial ou linha impar. */
        int need_band = !exact || (f.window_width % 32) != 0 ||
                        ((f.window_height - band_y0) % 2) != 0;
        /* Escala as 32 linhas desta faixa para memoria cacheada. */
        for (r = 0; need_band && r < 32; r++) {
            int y = band_y0 + r;
            uint32_t *dst = g_pres.band + (size_t)r * (size_t)f.window_width;
            const uint32_t *src;
            int i;
            if (y >= f.window_height)
                y = f.window_height - 1;
            if (g_pres.exact1x) {
                /* 720p: copia 1:1 com byte-swap. */
                src = fb + (size_t)y * RB4_FB_W;
                for (i = 0; i < RB4_FB_W; i++)
                    dst[i] = conv_px(src[i]);
            } else if (g_pres.exact15x) {
                /* 1080p: upscale 1,5x por padrao 2->3 px ([a,a,b]),
                 * sem gather nem divisao por pixel. Linhas idem:
                 * src = (y*2)/3. */
                src = fb + (size_t)((y * 2) / 3) * RB4_FB_W;
                for (i = 0; i < RB4_FB_W; i += 2) {
                    uint32_t a = conv_px(src[i]);
                    uint32_t b = conv_px(src[i + 1]);
                    int o = (i / 2) * 3;
                    dst[o] = a;
                    dst[o + 1] = a;
                    dst[o + 2] = b;
                }
            } else {
                src = fb + (size_t)g_pres.rowmap[y] * RB4_FB_W;
                for (i = 0; i < f.window_width; i++)
                    dst[i] = conv_px(src[g_pres.colmap[i]]);
            }
        }

        for (tx = 0; tx < tiles_x; tx++) {
            int x0 = tx * 32;
            if (x0 + 32 <= f.window_width &&
                (band_y0 + 32 <= f.window_height || exact)) {
                /* Tile inteiro: escreve em ordem de endereco (pares de
                 * linhas, grupos de 4 px), como recomenda a wiki de
                 * video do xexkit. volatile evita stores de 64 bits
                 * desalinhados em write-combined. */
                volatile uint32_t *tile = (volatile uint32_t *)f.pixels +
                    xex_video_tiled_index(f.window_x + x0,
                                          f.window_y + band_y0, f.pitch);
                int pair, grp;
                int pairs = (f.window_height - band_y0) / 2;
                /* v131: soff so depende da coluna do tile;
                 * fora do loop de pares (era ~1M div/mod/quadro
                 * em 1080p). Pixel identico. */
                int soff[32];
                if (exact && !g_pres.exact1x) {
                    int ci;
                    for (ci = 0; ci < 32; ci++) {
                        int x = x0 + ci;
                        soff[ci] = (x / 3) * 2 + (x % 3 == 2 ? 1 : 0);
                    }
                }
                if (pairs > 16) pairs = 16;
                for (pair = 0; pair < pairs; pair++) {
                    const uint32_t *even = g_pres.band +
                        (size_t)(pair * 2) * (size_t)f.window_width + x0;
                    const uint32_t *odd = even + f.window_width;
                    volatile uint32_t *out = tile + pair * 64;
                    int flip = (pair & 4) ? 4 : 0;
                    int ey = band_y0 + pair * 2;
                    /* v120: 720p 1:1 le por ponteiro de linha (v83:
                     * apresentacao 12,9 -> 8,3 ms; o present_px com
                     * multiplicacao por pixel regrediu na volta a
                     * base v80). Pixel identico. */
                    const uint32_t *feven = fb +
                        (size_t)ey * RB4_FB_W + x0;
                    const uint32_t *fodd = feven + RB4_FB_W;
                    /* v130: 1080p sem divisao/modulo por pixel:
                     * offsets de coluna do tile (32 divisoes por
                     * tile em vez de 1024) e linhas-fonte do par
                     * calculadas 1x. Mesmo mapeamento [a,a,b],
                     * pixel identico ao present_px. */
                    const uint32_t *seven = fb, *sodd = fb;
                    if (exact && !g_pres.exact1x) {
                        seven = fb + (size_t)((ey * 2) / 3) *
                                     RB4_FB_W;
                        sodd = fb + (size_t)(((ey + 1) * 2) / 3) *
                                    RB4_FB_W;
                    }
                    for (grp = 0; grp < 8; grp++) {
                        int xg = (grp ^ flip) * 4;
                        if (g_pres.exact1x) {
                            /* v247 desempenho: stores de 64 bits
                             * pareados (metade dos stores no
                             * front buffer write-combined; tile
                             * alinhado em 8 B, guardado). Pixel
                             * identico: palavra alta = 1o pixel
                             * no PPC big-endian. */
                            volatile uint64_t *out64 =
                                (volatile uint64_t *)out;
                            if ((((uintptr_t)out) & 7u) == 0) {
                                store_pair_swap(out64 + grp * 4 + 0,
                                                feven[xg + 0],
                                                feven[xg + 1]);
                                store_pair_swap(out64 + grp * 4 + 1,
                                                feven[xg + 2],
                                                feven[xg + 3]);
                                store_pair_swap(out64 + grp * 4 + 2,
                                                fodd[xg + 0],
                                                fodd[xg + 1]);
                                store_pair_swap(out64 + grp * 4 + 3,
                                                fodd[xg + 2],
                                                fodd[xg + 3]);
                            } else {
                                out[grp * 8 + 0] = conv_px(feven[xg + 0]);
                                out[grp * 8 + 1] = conv_px(feven[xg + 1]);
                                out[grp * 8 + 2] = conv_px(feven[xg + 2]);
                                out[grp * 8 + 3] = conv_px(feven[xg + 3]);
                                out[grp * 8 + 4] = conv_px(fodd[xg + 0]);
                                out[grp * 8 + 5] = conv_px(fodd[xg + 1]);
                                out[grp * 8 + 6] = conv_px(fodd[xg + 2]);
                                out[grp * 8 + 7] = conv_px(fodd[xg + 3]);
                            }
                        } else if (exact) {
                            out[grp * 8 + 0] = conv_px(seven[soff[xg + 0]]);
                            out[grp * 8 + 1] = conv_px(seven[soff[xg + 1]]);
                            out[grp * 8 + 2] = conv_px(seven[soff[xg + 2]]);
                            out[grp * 8 + 3] = conv_px(seven[soff[xg + 3]]);
                            out[grp * 8 + 4] = conv_px(sodd[soff[xg + 0]]);
                            out[grp * 8 + 5] = conv_px(sodd[soff[xg + 1]]);
                            out[grp * 8 + 6] = conv_px(sodd[soff[xg + 2]]);
                            out[grp * 8 + 7] = conv_px(sodd[soff[xg + 3]]);
                        } else {
                            out[grp * 8 + 0] = even[xg + 0];
                            out[grp * 8 + 1] = even[xg + 1];
                            out[grp * 8 + 2] = even[xg + 2];
                            out[grp * 8 + 3] = even[xg + 3];
                            out[grp * 8 + 4] = odd[xg + 0];
                            out[grp * 8 + 5] = odd[xg + 1];
                            out[grp * 8 + 6] = odd[xg + 2];
                            out[grp * 8 + 7] = odd[xg + 3];
                        }
                    }
                }
            } else {
                /* Tile parcial (borda da janela): caminho por pixel,
                 * a partir da faixa ja escalada. */
                int px, py;
                for (py = 0; py < 32; py++) {
                    int y = band_y0 + py;
                    if (y >= f.window_height)
                        break;
                    for (px = 0; px < 32; px++) {
                        int x = x0 + px;
                        if (x >= f.window_width)
                            break;
                        ((volatile uint32_t *)f.pixels)
                            [xex_video_tiled_index(f.window_x + x,
                                                   f.window_y + y,
                                                   f.pitch)] =
                            g_pres.band[(size_t)py *
                                            (size_t)f.window_width + x];
                    }
                }
            }
        }
    }
}

/* v191 (cenas travando): present direto do quadro da cena
 * (854x480 -> janela num passe nearest, sem o nearest duplo
 * 854->1280->1920 que gerava colunas 1/2/3 px e shimmer) e
 * sem reescrever o present nos periodos em que o quadro de
 * cena repete (12 fps em 60 Hz: 4 de 5 periodos). O rastreio
 * e por ponteiro de back buffer (2 buffers alternando): o
 * quadro novo e escrito nos dois primeiros presents e depois
 * so flipa. xex_video_present continua todo quadro (Guide). */
static int *g_cena_colmap, *g_cena_rowmap;
static int *g_cena_colfx, *g_cena_rowfx; /* v194 bilinear */
static int g_cena_map_win_w, g_cena_map_win_h;
static int g_cena_map_src_w, g_cena_map_src_h;
static const void *g_cena_buf_escrito[2];
static int g_cena_frame_escrito[2] = { -1, -1 };
static int g_cena_win_escrito[2][2];

static void cena_present_reset(void)
{
    g_cena_buf_escrito[0] = g_cena_buf_escrito[1] = NULL;
    g_cena_frame_escrito[0] = g_cena_frame_escrito[1] = -1;
}

/* v194 (Lucas: serrilhados nas cenas): upscale 854->1280
 * nearest gerava colunas/linhas 1-2 px alternando (degrau
 * andando a cada quadro). Bilinear com pesos 0..128, sem
 * redesenhar textura. no-tree-vectorize obrigatorio
 * (familia da ma-compilacao VMX da v162). */
static uint32_t cena_lerp_px(uint32_t a, uint32_t b, int w)
{
    uint32_t rb = ((a & 0x00ff00ffu) * (uint32_t)(128 - w) +
                   (b & 0x00ff00ffu) * (uint32_t)w) >> 7;
    uint32_t ga = (((a >> 8) & 0x00ff00ffu) * (uint32_t)(128 - w) +
                   ((b >> 8) & 0x00ff00ffu) * (uint32_t)w) >> 7;
    return (rb & 0x00ff00ffu) | ((ga & 0x00ff00ffu) << 8);
}
static uint32_t cena_bilinear(const uint32_t *px, int src_w,
                              int src_h, int x, int y)
{
    int sx = g_cena_colmap[x], sy = g_cena_rowmap[y];
    int fx = g_cena_colfx[x], fy = g_cena_rowfx[y];
    int sx1 = sx + 1 < src_w ? sx + 1 : sx;
    int sy1 = sy + 1 < src_h ? sy + 1 : sy;
    const uint32_t *r0 = px + (size_t)sy * (size_t)src_w;
    const uint32_t *r1 = px + (size_t)sy1 * (size_t)src_w;
    uint32_t top = fx ? cena_lerp_px(r0[sx], r0[sx1], fx) : r0[sx];
    uint32_t bot = fx ? cena_lerp_px(r1[sx], r1[sx1], fx) : r1[sx];
    return conv_px(fy ? cena_lerp_px(top, bot, fy) : top);
}

/* Retorna 1 se apresentou (ou ja estava apresentado neste
 * buffer), 0 p/ cair no present do fb. */
__attribute__((optimize("no-tree-vectorize")))
static int present_cena(xex_frame f, const uint32_t *px,
                        int src_w, int src_h, int frame)
{
    int tiles_x, tiles_y, tx, ty, i;
    if (!px || !f.pixels || src_w <= 0 || src_h <= 0 ||
        f.window_width <= 0 || f.window_height <= 0 ||
        f.window_width > 4096 || f.window_height > 4096)
        return 0;
    for (i = 0; i < 2; i++)
        if (g_cena_buf_escrito[i] == (const void *)f.pixels &&
            g_cena_frame_escrito[i] == frame &&
            g_cena_win_escrito[i][0] == f.window_width &&
            g_cena_win_escrito[i][1] == f.window_height)
            return 1; /* ja escrito neste buffer: so flipar */
    if (g_cena_map_win_w != f.window_width ||
        g_cena_map_win_h != f.window_height ||
        g_cena_map_src_w != src_w || g_cena_map_src_h != src_h ||
        !g_cena_colmap || !g_cena_rowmap ||
        !g_cena_colfx || !g_cena_rowfx) {
        free(g_cena_colmap); free(g_cena_rowmap);
        free(g_cena_colfx); free(g_cena_rowfx);
        g_cena_colmap = (int *)malloc((size_t)f.window_width *
                                      sizeof(int));
        g_cena_rowmap = (int *)malloc((size_t)f.window_height *
                                      sizeof(int));
        g_cena_colfx = (int *)malloc((size_t)f.window_width *
                                     sizeof(int));
        g_cena_rowfx = (int *)malloc((size_t)f.window_height *
                                     sizeof(int));
        if (!g_cena_colmap || !g_cena_rowmap ||
            !g_cena_colfx || !g_cena_rowfx) {
            free(g_cena_colmap); free(g_cena_rowmap);
            free(g_cena_colfx); free(g_cena_rowfx);
            g_cena_colmap = g_cena_rowmap = NULL;
            g_cena_colfx = g_cena_rowfx = NULL;
            return 0;
        }
        for (i = 0; i < f.window_width; i++) {
            int num = i * src_w * 128 / f.window_width;
            g_cena_colmap[i] = clampi(num >> 7, 0, src_w - 1);
            g_cena_colfx[i] = num & 127;
        }
        for (i = 0; i < f.window_height; i++) {
            int num = i * src_h * 128 / f.window_height;
            g_cena_rowmap[i] = clampi(num >> 7, 0, src_h - 1);
            g_cena_rowfx[i] = num & 127;
        }
        g_cena_map_win_w = f.window_width;
        g_cena_map_win_h = f.window_height;
        g_cena_map_src_w = src_w;
        g_cena_map_src_h = src_h;
        cena_present_reset();
    }
    tiles_x = (f.window_width + 31) / 32;
    tiles_y = (f.window_height + 31) / 32;
    for (ty = 0; ty < tiles_y; ty++) {
        int band_y0 = ty * 32;
        for (tx = 0; tx < tiles_x; tx++) {
            int x0 = tx * 32;
            if (x0 + 32 <= f.window_width &&
                band_y0 + 32 <= f.window_height) {
                volatile uint32_t *tile =
                    (volatile uint32_t *)f.pixels +
                    xex_video_tiled_index(f.window_x + x0,
                                          f.window_y + band_y0,
                                          f.pitch);
                int pair, grp;
                for (pair = 0; pair < 16; pair++) {
                    int ey = band_y0 + pair * 2;
                    volatile uint32_t *out = tile + pair * 64;
                    int flip = (pair & 4) ? 4 : 0;
                    for (grp = 0; grp < 8; grp++) {
                        int xg = (grp ^ flip) * 4;
                        out[grp * 8 + 0] = cena_bilinear(px, src_w, src_h, x0 + xg + 0, ey);
                        out[grp * 8 + 1] = cena_bilinear(px, src_w, src_h, x0 + xg + 1, ey);
                        out[grp * 8 + 2] = cena_bilinear(px, src_w, src_h, x0 + xg + 2, ey);
                        out[grp * 8 + 3] = cena_bilinear(px, src_w, src_h, x0 + xg + 3, ey);
                        out[grp * 8 + 4] = cena_bilinear(px, src_w, src_h, x0 + xg + 0, ey + 1);
                        out[grp * 8 + 5] = cena_bilinear(px, src_w, src_h, x0 + xg + 1, ey + 1);
                        out[grp * 8 + 6] = cena_bilinear(px, src_w, src_h, x0 + xg + 2, ey + 1);
                        out[grp * 8 + 7] = cena_bilinear(px, src_w, src_h, x0 + xg + 3, ey + 1);
                    }
                }
            } else {
                int px2, py;
                for (py = 0; py < 32; py++) {
                    int y = band_y0 + py;
                    if (y >= f.window_height) break;
                    for (px2 = 0; px2 < 32; px2++) {
                        int x = x0 + px2;
                        if (x >= f.window_width) break;
                        ((volatile uint32_t *)f.pixels)
                            [xex_video_tiled_index(f.window_x + x,
                                                   f.window_y + y,
                                                   f.pitch)] =
                            cena_bilinear(px, src_w, src_h, x, y);
                    }
                }
            }
        }
    }
    i = (g_cena_buf_escrito[0] == (const void *)f.pixels) ? 0 :
        (g_cena_buf_escrito[1] == (const void *)f.pixels) ? 1 :
        (g_cena_buf_escrito[0] == NULL) ? 0 : 1;
    g_cena_buf_escrito[i] = (const void *)f.pixels;
    g_cena_frame_escrito[i] = frame;
    g_cena_win_escrito[i][0] = f.window_width;
    g_cena_win_escrito[i][1] = f.window_height;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Entrada                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    uint16_t prev_buttons;
    uint16_t pending_pressed; /* bordas aguardando um passo de simulacao */
    int pending_left, pending_right, pending_up, pending_down;
    float prev_axis;
    float prev_axis_y;
} PadState;

static float stick_axis(int16_t lx)
{
    /* Zona morta de 30% (pedido do Lucas, 2026-12-22: o LS dele
     * tem drift leve e 30% resolvia em outro jogo). */
    const int dead = 9830; /* 30% de 32767 */
    int v = lx;
    float a;
    if (v > -dead && v < dead)
        return 0.0f;
    a = (float)(v > 0 ? v - dead : v + dead) / (float)(32767 - dead);
    if (a > 1.0f) a = 1.0f;
    if (a < -1.0f) a = -1.0f;
    return a;
}

/* controls_alt: 0=padrao (A pula/confirma, B volta);
 * 1=alternativo (B pula/confirma, A volta). */
static void pad_to_input(PadState *ps, const xex_pad *pad, Rb4Input *in,
                         int controls_alt)
{
    uint16_t pressed = (uint16_t)(pad->buttons & ~ps->prev_buttons);
    float axis = stick_axis(pad->lx);
    float axis_y = stick_axis(pad->ly); /* positivo = para cima */
    uint16_t jump_btn = controls_alt ? XEX_PAD_B : XEX_PAD_A;
    uint16_t back_btn = controls_alt ? XEX_PAD_A : XEX_PAD_B;

    ps->pending_pressed = (uint16_t)(ps->pending_pressed | pressed);
    if (axis < -0.5f && ps->prev_axis >= -0.5f)
        ps->pending_left = 1;
    if (axis > 0.5f && ps->prev_axis <= 0.5f)
        ps->pending_right = 1;
    if (axis_y > 0.5f && ps->prev_axis_y <= 0.5f)
        ps->pending_up = 1;
    if (axis_y < -0.5f && ps->prev_axis_y >= -0.5f)
        ps->pending_down = 1;
    ps->prev_axis = axis;
    ps->prev_axis_y = axis_y;
    ps->prev_buttons = pad->buttons;

    memset(in, 0, sizeof(*in));
    in->axis = axis;
    /* v112: esquerda+direita juntas cancelam, como menus. */
    if ((pad->buttons & XEX_PAD_LEFT) &&
        !(pad->buttons & XEX_PAD_RIGHT))
        in->axis = -1.0f;
    if ((pad->buttons & XEX_PAD_RIGHT) &&
        !(pad->buttons & XEX_PAD_LEFT))
        in->axis = 1.0f;
    if ((pad->buttons & XEX_PAD_LEFT) &&
        (pad->buttons & XEX_PAD_RIGHT))
        in->axis = 0.0f; /* v130: opostos cancelam de verdade */
    in->jump_pressed = (ps->pending_pressed & jump_btn) != 0;
    in->jump_held = (pad->buttons & jump_btn) != 0;
    in->left_pressed = ((ps->pending_pressed & XEX_PAD_LEFT) != 0) ||
                       ps->pending_left;
    in->right_pressed = ((ps->pending_pressed & XEX_PAD_RIGHT) != 0) ||
                        ps->pending_right;
    in->up_pressed = ((ps->pending_pressed & XEX_PAD_UP) != 0) ||
                     ps->pending_up;
    in->down_pressed = ((ps->pending_pressed & XEX_PAD_DOWN) != 0) ||
                       ps->pending_down;
    in->up_held = ((pad->buttons & XEX_PAD_UP) != 0) || axis_y > 0.5f;
    in->down_held = ((pad->buttons & XEX_PAD_DOWN) != 0) || axis_y < -0.5f;
    in->confirm_pressed = (ps->pending_pressed &
                           (jump_btn | XEX_PAD_START)) != 0;
    in->back_pressed = (ps->pending_pressed & back_btn) != 0;
    in->pause_pressed = (ps->pending_pressed & XEX_PAD_START) != 0;
    in->restart_pressed = (ps->pending_pressed & XEX_PAD_RB) != 0;
    in->prev_world_pressed = (ps->pending_pressed & XEX_PAD_LB) != 0;
    in->next_world_pressed = (ps->pending_pressed & XEX_PAD_RB) != 0;
}

static void pad_clear_pending(PadState *ps)
{
    ps->pending_pressed = 0;
    ps->pending_left = 0;
    ps->pending_right = 0;
    ps->pending_up = 0;
    ps->pending_down = 0;
}

/* ------------------------------------------------------------------ */
/* Erro de arquivos                                                    */
/* ------------------------------------------------------------------ */

static int file_exists(const char *path)
{
    /* v247: dados moram nos 4 pacotes .pak (fallback solto
     * continua valendo p/ save e bases antigas). */
    return rb4_file_exists(path);
}

/* Tela de erro bem visivel (fundo vermelho escuro, moldura e X brancos)
 * ate o jogador apertar A ou Back+Start. O detalhe vai para o log e
 * para a notificacao do Guide. */
static int error_screen(const char *notify_text)
{
    uint32_t *fb = (uint32_t *)malloc((size_t)RB4_FB_W * RB4_FB_H *
                                      sizeof(uint32_t));
    uint16_t prev = 0;
    int x, y;
    if (!fb)
        return 1;
    for (y = 0; y < RB4_FB_H; y++) {
        for (x = 0; x < RB4_FB_W; x++) {
            uint32_t c = 0xFF40060Cu;
            int border = (x < 12 || x >= RB4_FB_W - 12 ||
                          y < 12 || y >= RB4_FB_H - 12);
            int diag1 = (x * RB4_FB_H - y * RB4_FB_W > -4000 &&
                         x * RB4_FB_H - y * RB4_FB_W < 4000);
            int diag2 = (x * RB4_FB_H + y * RB4_FB_W >
                             RB4_FB_W * RB4_FB_H - 4000 &&
                         x * RB4_FB_H + y * RB4_FB_W <
                             RB4_FB_W * RB4_FB_H + 4000);
            if (border || diag1 || diag2)
                c = 0xFFFFFFFFu;
            fb[(size_t)y * RB4_FB_W + x] = c;
        }
    }
    xex_notify(notify_text);
    for (;;) {
        xex_pad pad;
        xex_frame f = xex_video_begin();
        uint16_t pressed;
        xex_input_get(0, &pad);
        pressed = (uint16_t)(pad.buttons & ~prev);
        prev = pad.buttons;
        if (!xex_video_guide_visible() &&
            ((pressed & XEX_PAD_A) ||
             ((pad.buttons & XEX_PAD_BACK) &&
              (pad.buttons & XEX_PAD_START))))
            break;
        present_fb(f, fb);
        xex_video_present();
    }
    free(fb);
    return 1;
}

/* ------------------------------------------------------------------ */
/* Principal                                                           */
/* ------------------------------------------------------------------ */

static Rb4Game g_game; /* estatico: grande demais para a stack */
static Rb4Audio g_audio;
static int g_audio_open;

/* Mantem ~12 quadros na fila do driver (v77: com 5, o log do
 * console deu 19% de underrun em gameplay; ver
 * Audio.md do xexkit). Chamado varias vezes por quadro de video.
 * Limitado a 32 iteracoes: nunca pode virar loop preso. */
static void audio_fill(void)
{
    int guard;
    if (!g_audio_open)
        return;
    for (guard = 0; guard < 32 && xex_audio_queued() < 12; guard++) {
        float *f = xex_audio_next();
        if (!f)
            break;
        rb4_audio_render_frame(&g_audio, f);
        xex_audio_queue();
    }
}

/* v248 (ideia do Lucas: travar nos 30 fps igual GameCube):
 * espera ate o deadline de cadencia da iteracao (60 Hz),
 * dormindo em fatias curtas com refill de audio no meio
 * (wiki Time.md do xexkit: 30 fps = dormir ate alvo da
 * time base, em fatias se o audio precisa de refill).
 * Render+present so em quadros alternados (rb4_pacer_* em
 * rb4.h): imagem a 30 fps estaveis, simulacao/controle/
 * audio a 60 Hz, mecanica e velocidade identicas. */
static void pace_wait(Rb4FramePacer *pacer, uint64_t freq)
{
    uint64_t period = freq / 60;
    uint64_t wait = rb4_pacer_wait(pacer, xex_timebase(), period);
    uint64_t target;
    if (wait == 0)
        return;
    target = xex_timebase() + wait;
    /* v249: le o proximo chunk da musica no tempo ocioso;
     * sem fread do pendrive no meio do quadro. */
    if (g_audio_open)
        rb4_audio_prefetch(&g_audio);
    for (;;) {
        uint64_t now = xex_timebase();
        uint64_t remain;
        unsigned ms;
        if (now >= target)
            break;
        remain = target - now;
        ms = (unsigned)(remain * 1000 / freq);
        if (ms > 1) {
            xex_sleep_ms(ms - 1); /* acorda ~1 ms antes */
            audio_fill();
        } else {
            /* ultimo milissegundo: o sleep do kernel pode
             * terminar cedo (wiki), entao gira curto. */
            audio_fill();
            while (xex_timebase() < target) {
            }
            break;
        }
    }
}

/* Sem tela de carregamento (Lucas: "tire a tela de
 * carregamento que voce fez, ela esta muito feia e no jogo
 * original nao tem isso"; item separado na v70): sem tela
 * de carregamento desenhada. O primeiro quadro ja e o menu
 * (o .argb da tela cheia do idioma salvo, lido direto), e
 * durante a carga o callback so reapresenta esse mesmo quadro
 * (mantem XAM/Guide vivo) e loga cada etapa com flush, sem
 * voltar a tela preta da v4. Caches adiados e menu antes do
 * audio continuam como estavam. */
static uint32_t *g_load_fb;
static int g_loading_phase;
static uint64_t g_load_last_present;

static void present_first_frame(void)
{
    uint64_t now, freq;
    xex_frame f;
    /* v169 (cenas/cargas travando): fora do boot, reapresenta
     * o fb atual do jogo + audio_fill tambem no progresso de
     * carga (antes so no boot: selecionar fase 1/46/61 e o
     * FIM->proxima congelavam a tela no seletor/preto e a
     * fila de audio de ~64 ms drenava ate o silencio durante
     * a carga inteira). Sem log/escrita novos; throttle de
     * 80 ms igual ao do boot. */
    uint32_t *fb = g_loading_phase ? g_load_fb : g_game.fb;
    if (!fb)
        return;
    freq = xex_timebase_freq();
    now = xex_timebase();
    if (freq && g_load_last_present &&
        (now - g_load_last_present) * 1000 / freq < 80)
        return; /* no maximo ~12 presents/s durante a carga */
    g_load_last_present = now;
    f = xex_video_begin();
    present_fb(f, fb);
    xex_video_present();
    audio_fill();
}

/* Le o menu do idioma salvo direto para o framebuffer inicial.
 * Se faltar, g_load_fb fica zerado e o primeiro quadro e preto
 * por instantes (a tela de erro cobre arquivo ausente). */
static void load_menu_first_frame(void)
{
    static const char *menus[3] = {
        "game:/redball4/assets/rb4-menu-screen.argb",
        "game:/redball4/assets/rb4-menu-screen-es.argb",
        "game:/redball4/assets/rb4-menu-screen-en.argb"
    };
    int lang = 0, i;
    FILE *f;
    long total = (long)RB4_FB_W * RB4_FB_H * (long)sizeof(uint32_t);
    for (i = 0; i < 2; i++) {
        char buf[512];
        f = fopen(i == 0 ? "game:/redball4-save.txt"
                         : "hdd:/redball4-save.txt", "r");
        if (!f)
            continue;
        {
            size_t n = fread(buf, 1, sizeof(buf) - 1, f);
            if (n > 0) {
                char *p;
                buf[n] = 0;
                /* Formato real do save: idioma=pt|es|en (o digito
                 * antigo nunca existiu; sem isto o primeiro quadro
                 * era sempre o menu em portugues). */
                p = strstr(buf, "idioma=");
                if (p) {
                    p += 7;
                    if (strncmp(p, "es", 2) == 0)
                        lang = 1;
                    else if (strncmp(p, "en", 2) == 0)
                        lang = 2;
                    else if (strncmp(p, "pt", 2) == 0)
                        lang = 0;
                    else if (p[0] >= '0' && p[0] <= '2')
                        lang = p[0] - '0';
                }
            }
        }
        fclose(f);
        break;
    }
    /* v169 (abertura do menu, pedido do Lucas): o primeiro
     * quadro e o cenario vazio da animacao de abertura (sem
     * logo YoHoHo, sem redes sociais), nao o menu assado --
     * senao a abertura nasceria pronta e voltaria atras.
     * Mesmo caminho do motor: aceita .argb cru e a leve
     * comprimida sem perda. Se faltar, cai no menu assado do
     * idioma como antes. */
    if (rb4_load_argb_file(
            "game:/redball4/assets/rb4-menu-abertura-fundo.argb",
            g_load_fb, total) != 0 &&
        rb4_load_argb_file(menus[lang], g_load_fb, total) != 0 &&
        lang != 0)
        rb4_load_argb_file(menus[0], g_load_fb, total);
}

/* Callback de progresso do motor: loga a etapa (flush) e, durante
 * a inicializacao, reapresenta o menu (quadro identico, sem
 * tela de carregamento). Fora da fase de carga so loga. */
static void log_heap_raw(const char *onde)
{
    struct mallinfo mi = mallinfo();
    char buf[192], linha[224];
    snprintf(buf, sizeof(buf),
             "heap %s: arena %lu KB, usado %lu KB, livre %lu KB, "
             "blocos livres %lu",
             onde,
             (unsigned long)(mi.arena / 1024),
             (unsigned long)(mi.uordblks / 1024),
             (unsigned long)(mi.fordblks / 1024),
             (unsigned long)mi.ordblks);
    log_stage_format(linha, sizeof(linha), buf);
    log_line_raw(linha);
}

static void log_heap(const char *onde)
{
    log_heap_raw(onde);
    if (g_log)
        fflush(g_log);
}

/* v158: capacidades/fallbacks das arenas no log (antes a
 * degradacao era silenciosa no console). Uma linha no boot
 * e no fase-pronta, sem escrita por sprite. */
static void log_arena_raw(const char *onde)
{
    char buf[224], linha[256];
    snprintf(buf, sizeof(buf),
             "arena %s: permanente %ld KB (pico usado %ld KB, "
             "fallbacks %d), transitoria %ld KB (fallbacks %d, "
             "pinada %d)",
             onde,
             rb4_level_arena_capacity() / 1024,
             rb4_level_arena_highwater() / 1024,
             rb4_level_arena_fallbacks(),
             rb4_transient_capacity() / 1024,
             rb4_transient_fallbacks(),
             rb4_transient_pinned());
    log_stage_format(linha, sizeof(linha), buf);
    log_line_raw(linha);
}

/* v156 (diagnostico, uma camada so): a v155-seletor-leve
 * travou no console apos "etapa fase (2/75)" entrando pelo
 * seletor, falsificando "erro so na passagem direta". Como
 * as sub-etapas ficavam em RAM, o log nao diz onde dentro
 * da carga parou. Nesta build cada sub-etapa da carga e
 * escrita com flush na hora (fase-json/liberou/parse/
 * sprite1/sprites/caches/fundo); nada mais muda: mesmo
 * motor, mesma arena, mesmo visual/mecanicas. A ultima
 * linha do log passa a apontar a sub-etapa exata. */
static void boot_progress(void *ctx, const char *stage, int done, int total)
{
    char buf[160];
    (void)ctx;
    /* v191: entrada/saida de cena sem flush nem re-present no
     * periodo critico (linha fica em RAM e sai no proximo
     * flush fora da cena). */
    if (strncmp(stage, "cena", 4) == 0) {
        char linha[224];
        snprintf(buf, sizeof(buf), "etapa %s (%d/%d)",
                 stage, done, total);
        log_stage_format(linha, sizeof(linha), buf);
        log_line_raw(linha);
        return;
    }
    if (strncmp(stage, "fase", 4) == 0) {
        if (strcmp(stage, "fase") == 0) {
            g_carga_marcas_n = 0;
            snprintf(buf, sizeof(buf), "etapa %s (%d/%d)",
                     stage, done, total);
            log_stage(buf);
        } else if (strcmp(stage, "fase-pronta") == 0 ||
                   strcmp(stage, "fase-faltou") == 0) {
            carga_marcas_flush();
            snprintf(buf, sizeof(buf), "etapa %s (%d/%d)",
                     stage, done, total);
            log_stage_format(g_carga_marcas[0],
                             sizeof(g_carga_marcas[0]), buf);
            log_line_raw(g_carga_marcas[0]);
            log_heap_raw(stage);
            log_arena_raw(stage);
            if (g_log)
                fflush(g_log);
        } else {
            /* v156: flush imediato da sub-etapa (diagnostico) */
            snprintf(buf, sizeof(buf), "etapa %s (%d/%d)",
                     stage, done, total);
            log_stage(buf);
        }
        present_first_frame(); /* v169: fb+audio na carga */
        return;
    }
    /* Marcas em RAM do boot (fase-json etc. sem etapa fase)
     * saem aqui, fora da carga, junto do flush desta linha. */
    carga_marcas_flush();
    snprintf(buf, sizeof(buf), "etapa %s (%d/%d)", stage, done, total);
    log_stage(buf);
    /* v124: seletor/cena/telas so linha de log, SEM crash.txt
     * nem heap. v169: reapresenta fb+audio_fill tambem fora
     * do boot (throttle em present_first_frame). */
    present_first_frame();
}

int main(int argc, char **argv)
{
    /* v247 (Lucas: 1121 arquivos): so 4 pacotes de dados
     * junto do default.xex; conferir o manifest dentro do
     * pacote prova indice legivel, nao so o arquivo. */
    static const char *required[] = {
        "game:/dados-sprites.pak",
        "game:/dados-fases.pak",
        "game:/dados-audio.pak",
        "game:/dados-cenas.pak",
        "game:/redball4/assets/manifest.json",
        "game:/levels/redball4/world1/level01.json",
    };
    char buf[256];
    int i, missing = 0;
    PadState ps;
    uint64_t freq, prev_tb;
    int first_frame = 1;
    int guide_was_visible = 0;
    int estado_anterior = -1;
    int mundo_anterior = -1;
    long stat_frames = 0; /* quadros apresentados (30 fps) */
    Rb4FramePacer pacer;
    double stat_dt = 0.0, stat_sim = 0.0, stat_render = 0.0;
    double stat_present = 0.0, stat_work_max = 0.0, stat_audio = 0.0;
    (void)argc;
    (void)argv;

    xex_mount_devices();
    log_open();
    snprintf(buf, sizeof(buf),
#if RB4_FIM_VOLTA_SELETOR && RB4_TESTE_TUDO_LIBERADO
             "Red Ball 4 Xbox 360 v253-seletor-testes v253-seletor-leve-testes "
             "(fim volta ao seletor, todas as fases liberadas) - build %s %s",
#elif RB4_FIM_VOLTA_SELETOR
             "Red Ball 4 Xbox 360 v253-seletor v253-seletor-leve "
             "(fim de fase volta ao seletor) - build %s %s",
#elif RB4_TESTE_TUDO_LIBERADO
             "Red Ball 4 Xbox 360 v253-testes v253-leve-testes (todas as fases "
             "liberadas) - build %s %s",
#else
             "Red Ball 4 Xbox 360 v253 v253-leve - build %s %s",
#endif
             __DATE__, __TIME__);
    log_line(buf);
    log_stage("inicio: conferindo arquivos");

    for (i = 0; i < (int)(sizeof(required) / sizeof(required[0])); i++) {
        if (!file_exists(required[i])) {
            snprintf(buf, sizeof(buf), "FALTA arquivo: %s", required[i]);
            log_line(buf);
            missing++;
        }
    }
    log_stage("arquivos conferidos");

    /* v247 (Lucas: travando; divisao CPU/GPU): superficie do
     * titulo = framebuffer 1280x720 e o scaler da GPU amplia
     * para a saida (1080p na TV dele). Antes a CPU escrevia o
     * upscale 1,5x inteiro no front buffer 1920x1080
     * (~2,07 Mpx/quadro em memoria write-combined); agora
     * escreve 1:1 os 1280x720 (~0,92 Mpx, -55%) e a GPU faz o
     * redimensionamento, como ele pediu. CPU fica com logica,
     * fisica/colisoes, controle e carga; desenho dos sprites
     * segue no framebuffer (o xexkit nao tem caminho de quads/
     * shaders da GPU -- roadmap dele), mas resize/transparencia
     * final da apresentacao saem da CPU. describe_display
     * anuncia front 1280x720 -> saida, o caminho do Guide. */
    xex_video_native = 1;
    xex_video_surface_width = RB4_FB_W;
    xex_video_surface_height = RB4_FB_H;
    log_stage("video: xex_video_init");
    if (xex_video_init() != 0) {
        snprintf(buf, sizeof(buf), "xex_video_init falhou: %s",
                 xex_video_error());
        log_line(buf);
        xex_notify("Red Ball 4: falha de video");
        xex_sleep_ms(3000);
        return 1;
    }
    log_stage("video aberto");

    if (missing > 0) {
        log_line("Arquivos ausentes: confira se os 4 pacotes "
                 "dados-*.pak estao junto do default.xex");
        return error_screen("Red Ball 4: faltam arquivos do jogo "
                            "(veja redball4.log)");
    }

    /* Primeiro quadro = o menu, ANTES da carga pesada, e
     * reapresentado durante ela via callback de progresso (sem
     * tela de carregamento). Caches de placement adiados:
     * um por quadro ja com o menu na tela. */
    g_load_fb = (uint32_t *)calloc((size_t)RB4_FB_W * RB4_FB_H,
                                   sizeof(uint32_t));
    load_menu_first_frame();
    g_loading_phase = 1;
    log_stage("primeiro quadro: menu");
    present_first_frame();
    log_stage("motor: rb4_init");
    if (rb4_init_ex(&g_game, "game:", boot_progress, NULL, 0) /* v124: caches na carga, como v60 */ != 0) {
        g_loading_phase = 0;
        log_line("rb4_init falhou (assets ou level01.json invalidos)");
        return error_screen("Red Ball 4: erro ao carregar o jogo "
                            "(veja redball4.log)");
    }
    g_loading_phase = 0;
    /* v151: g_load_fb (3,6 MB) so serve ao primeiro quadro do
     * boot; confirmado morto no gameplay (present_first_frame
     * so roda com g_loading_phase, que nunca volta a 1, e
     * guarda !g_load_fb). Liberado aqui, como ja era. */
    free(g_load_fb);
    g_load_fb = NULL;
    log_stage("motor carregado");
    /* Save: o motor ja tentou game:/redball4-save.txt; se a pasta do
     * jogo for somente leitura (Xenia), o save pode estar em hdd:/. */
    /* v137: hdd:/ vence se tiver seq maior (game:/ virou somente
     * leitura depois de ter save) ou se game:/ estiver ilegivel;
     * antes so carregava se game:/ nao existisse. */
    if (file_exists("hdd:/redball4-save.txt") &&
        rb4_save_peek_seq("hdd:/redball4-save.txt") >
        rb4_save_peek_seq("game:/redball4-save.txt")) {
        rb4_save_load(&g_game, "hdd:/redball4-save.txt");
        g_game.char_cursor = g_game.character;
        /* v140: personagem do save hdd:/ pode diferir do de
         * game:/; expressoes dele agora, no boot, nao na
         * primeira transicao p/ a fase. */
        rb4_preload_character_expressions(&g_game);
        /* v102: seletor abre na fase do save tambem neste
         * caminho (v101 so sincronizava no init). */
        {
            int lv = g_game.unlocked_levels;
            if (lv < 1) lv = 1;
            if (lv > RB4_LEVEL_COUNT) lv = RB4_LEVEL_COUNT;
            g_game.selector_world = (lv - 1) / RB4_LEVELS_PER_WORLD;
            g_game.selector_cursor = (lv - 1) % RB4_LEVELS_PER_WORLD;
        }
        log_line("save carregado de hdd:/redball4-save.txt");
    }
    snprintf(buf, sizeof(buf), "carregado: %d sprites, %d segmentos, "
             "%d estrelas, personagem %d, musica %d, som %d, "
             "controles %s, idioma %s", g_game.sprite_count,
             g_game.level.segment_count, g_game.level.coin_count,
             g_game.character, g_game.music_on, g_game.sound_on,
             g_game.controls_alt ? "alternativo" : "padrao",
             g_game.language == RB4_LANG_ES ? "es" :
             g_game.language == RB4_LANG_EN ? "en" : "pt");
    log_line(buf);

    /* Menu na tela antes de qualquer audio: se o driver de audio
     * travar, o log mostra e o menu ja apareceu. */
    log_stage("menu: primeiro quadro");
    rb4_render(&g_game);
    {
        xex_frame f = xex_video_begin();
        present_fb(f, g_game.fb);
        xex_video_present();
    }
    log_stage("menu apresentado");

    /* Audio: musica em streaming + efeitos, respeitando os toggles
     * salvos. Falha de audio nao impede o jogo de abrir. */
    {
        int loaded;
        log_stage("audio: abrindo arquivos");
        loaded = rb4_audio_init(&g_audio, "game:");
        rb4_audio_set_musica(&g_audio, g_game.music_on);
        rb4_audio_set_som(&g_audio, g_game.sound_on);
        snprintf(buf, sizeof(buf), "audio: %d sons carregados "
                 "(musica %u frames)",
                 loaded, rb4_audio_musica_frames(&g_audio));
        log_line(buf);
        log_stage("audio: xex_audio_open");
        g_audio_open = (xex_audio_open() == 0);
        snprintf(buf, sizeof(buf),
                 "audio: driver %s, musica %d, som %d",
                 g_audio_open ? "aberto" : "FALHOU (segue sem som)",
                 g_game.music_on, g_game.sound_on);
        log_line(buf);
        audio_fill();
        log_stage("audio pronto; entrando no loop");
        log_heap("boot");
        log_arena_raw("boot");
        if (g_log)
            fflush(g_log);
    }

    memset(&ps, 0, sizeof(ps));
    freq = xex_timebase_freq();
    if (freq == 0)
        freq = 49875000;
    prev_tb = xex_timebase();
    rb4_pacer_reset(&pacer);

    for (;;) {
        /* v248: cadencia 60 Hz por iteracao; render+present
         * so em quadros alternados = trava de 30 fps. No
         * quadro pulado nem begin nem present: a imagem
         * anterior fica 2 periodos na tela. Guide apresenta
         * todo quadro (composicao do XAM). */
        int guide = xex_video_guide_visible();
        int present_this;
        xex_frame f;
        uint64_t now;
        uint64_t work_start;
        float frame_dt;
        xex_pad pad;
        Rb4Input in;
        pace_wait(&pacer, freq);
        present_this = rb4_pacer_present(&pacer, guide);
        if (present_this)
            f = xex_video_begin(); /* espera o flip anterior */
        else
            memset(&f, 0, sizeof(f));
        now = xex_timebase();

        if (first_frame) {
            frame_dt = RB4_FIXED_DT;
            first_frame = 0;
            {
                int dx, dy, dw, dh;
                rb4_present_rect(f.window_width, f.window_height,
                                 &dx, &dy, &dw, &dh);
                snprintf(buf, sizeof(buf),
                         "janela %dx%d pitch %d origem %d,%d destino "
                         "%d,%d %dx%d (full-bleed) interno %dx%d "
                         "native=%d saida %dx%d modo=%s",
                         f.window_width, f.window_height, f.pitch,
                         f.window_x, f.window_y, dx, dy, dw, dh,
                         RB4_FB_W, RB4_FB_H, xex_video_native,
                         xex_video_output_width,
                         xex_video_output_height,
                         (f.window_width == RB4_FB_W &&
                          f.window_height == RB4_FB_H &&
                          xex_video_output_width > RB4_FB_W)
                             ? "1:1+scaler-GPU" :
                         (f.window_width == RB4_FB_W &&
                          f.window_height == RB4_FB_H) ? "1:1" :
                         (f.window_width == RB4_FB_W * 3 / 2 &&
                          f.window_height == RB4_FB_H * 3 / 2)
                             ? "1.5x-2para3" : "gather");
                log_line(buf);
                log_line("trava de 30 fps: render/present em "
                         "quadros alternados, simulacao e "
                         "controle a 60 Hz");
            }
        } else {
            frame_dt = (float)((double)(now - prev_tb) / (double)freq);
        }
        prev_tb = now;

        xex_input_get(0, &pad);
        if (!guide &&
            (pad.buttons & XEX_PAD_BACK) && (pad.buttons & XEX_PAD_START))
            break;

        /* v129: Guide nao grava log com flush em gameplay/fim
         * (escrita no pendrive ao retomar); adia p/ estado
         * seguro. */
        {
            static int guide_log_pending;
            if (guide != guide_was_visible) {
                guide_log_pending = guide ? 1 : 2;
                guide_was_visible = guide;
            }
            if (guide_log_pending &&
                g_game.state != RB4_STATE_JOGANDO &&
                g_game.state != RB4_STATE_FIM &&
                g_game.state != RB4_STATE_CENA) {
                snprintf(buf, sizeof(buf), "guide %s (estado %d)",
                         guide_log_pending == 1 ? "abriu" : "fechou",
                         (int)g_game.state);
                log_line(buf);
                guide_log_pending = 0;
            }
        }
        work_start = xex_timebase();
        if (guide) {
            /* Guide aberto: congela a simulacao, mas CONTINUA
             * renderizando/apresentando o ultimo quadro a cada volta
             * do loop (swap todo quadro, como pede a wiki do xexkit:
             * e o VdSwap que entrega a superficie do XAM e mantem o
             * jogo composto atras do overlay). Bordas descartadas. */
            memset(&in, 0, sizeof(in));
            pad_clear_pending(&ps);
            ps.prev_buttons = pad.buttons;
            /* v103: analogico mexido no Guide nao anda ao fechar. */
            ps.prev_axis = stick_axis(pad.lx);
            ps.prev_axis_y = stick_axis(pad.ly);
            rb4_update(&g_game, &in, 0.0f);
            /* v136: evento gerado antes do Guide nao toca
             * atrasado ao fechar. */
            (void)rb4_take_audio_events(&g_game);
            /* v130: loop da serra nao segue sob o Guide (o
             * nivel so era atualizado fora dele). */
            rb4_audio_set_serra(&g_audio, 0.0f);
            rb4_audio_set_esteira(&g_audio, 0.0f);
        } else {
            float dt_clamped = frame_dt > 0.25f ? 0.25f : frame_dt;
            int will_step = (g_game.accumulator + dt_clamped >=
                             RB4_FIXED_DT);
            pad_to_input(&ps, &pad, &in, g_game.controls_alt);
            rb4_update(&g_game, &in, frame_dt);
            if (will_step)
                pad_clear_pending(&ps);
        }
        if (!guide) {
            /* Musica do mundo atual (menu = mundo 1, seletor segue a
             * pagina, fase segue o mundo da fase). */
            int mundo = 0; /* menu */
            if (g_game.state == RB4_STATE_CENA)
                mundo = 10 + (g_game.scene_id >= 0 ? g_game.scene_id : 0);
            else if ((g_game.state == RB4_STATE_JOGANDO ||
                      g_game.state == RB4_STATE_PAUSA) &&
                     g_game.level.boss.present &&
                     !g_game.level.boss.defeated)
                mundo = g_game.level.world == 3 ? 7 : 6;
            else if (g_game.state == RB4_STATE_SELETOR)
                mundo = g_game.selector_world + 1;
            else if (g_game.state == RB4_STATE_JOGANDO ||
                     g_game.state == RB4_STATE_PAUSA ||
                     g_game.state == RB4_STATE_FIM ||
                     g_game.state == RB4_STATE_GAMEOVER)
                mundo = g_game.level.world > 0 ? g_game.level.world : 1;
            if (mundo != mundo_anterior) {
                /* v126: sem flush de log no wipe-in/gameplay. */
                if (g_game.state != RB4_STATE_JOGANDO &&
                    g_game.state != RB4_STATE_FIM &&
                    g_game.state != RB4_STATE_CENA) {
                    snprintf(buf, sizeof(buf),
                             "musica: trocando para mundo %d (estado %d)",
                             mundo, (int)g_game.state);
                    log_stage(buf);
                }
                mundo_anterior = mundo;
            }
            rb4_audio_set_musica_mundo(&g_audio, mundo);
            /* v75: audio da cena segue o toggle de SOM (nao some
             * ao desligar a musica); fora de cena, musica. */
            rb4_audio_set_musica(&g_audio,
                g_game.state == RB4_STATE_CENA ? g_game.sound_on
                                               : g_game.music_on);
            rb4_audio_set_som(&g_audio, g_game.sound_on);
            rb4_audio_set_serra(&g_audio,
                g_game.state == RB4_STATE_JOGANDO
                    ? g_game.saw_near : 0.0f);
            rb4_audio_set_esteira(&g_audio,
                g_game.state == RB4_STATE_JOGANDO
                    ? g_game.conveyor_near : 0.0f);
            rb4_audio_play_events(&g_audio,
                                  rb4_take_audio_events(&g_game));
        }
        if ((int)g_game.state != estado_anterior) {
            /* v126: sem flush de log entrando em gameplay/fim
             * (diagnostico do hang esta nas etapas fase*). */
            if (g_game.state != RB4_STATE_JOGANDO &&
                g_game.state != RB4_STATE_FIM &&
                g_game.state != RB4_STATE_CENA &&
                estado_anterior != (int)RB4_STATE_CENA) {
                snprintf(buf, sizeof(buf),
                         "estado %d -> %d (fase %d, seletor mundo %d)",
                         estado_anterior, (int)g_game.state,
                         g_game.current_level, g_game.selector_world + 1);
                log_stage(buf);
            }
            /* v120: emite a janela parcial ao trocar de estado
             * (antes o gameplay lento nunca fechava 300 quadros e
             * o log ficava cego onde estava o lag). */
            /* v128: mesmo gate das linhas acima -- parcial nao
             * grava+flush entrando em gameplay/fim (era escrita
             * no pendrive bem no wipe-in). A janela fecha e os
             * numeros do estado anterior se perdem; o proximo
             * parcial fora de gameplay volta a registrar. */
            if (stat_frames >= 30 && stat_dt > 0.0 &&
                g_game.state != RB4_STATE_JOGANDO &&
                g_game.state != RB4_STATE_FIM &&
                g_game.state != RB4_STATE_CENA &&
                estado_anterior != (int)RB4_STATE_CENA) {
                snprintf(buf, sizeof(buf),
                         "%ld quadros (parcial): %.1f fps, dt medio "
                         "%.2f ms, sim %.2f ms, render %.2f ms, "
                         "apresentacao %.2f ms, audio %.2f ms, "
                         "trabalho max %.2f ms, estado %d, fase %d",
                         stat_frames,
                         (double)stat_frames / stat_dt,
                         stat_dt * 1000.0 / (double)stat_frames,
                         stat_sim / (double)stat_frames,
                         stat_render / (double)stat_frames,
                         stat_present / (double)stat_frames,
                         stat_audio / (double)stat_frames,
                         stat_work_max, estado_anterior,
                         g_game.current_level);
                log_line(buf);
            }
            estado_anterior = (int)g_game.state;
            /* v77: janela de estatisticas por estado (antes a
             * janela da cena misturava menu/carga/gameplay). */
            stat_frames = 0; stat_dt = 0.0; stat_sim = 0.0;
            stat_render = 0.0; stat_present = 0.0;
            stat_work_max = 0.0; stat_audio = 0.0;
        }
        if (!guide) { /* v103: cena nao dessincroniza no Guide */
            uint64_t t_a = xex_timebase();
            audio_fill();
            stat_audio += (double)(xex_timebase() - t_a) * 1000.0 /
                          (double)freq;
        }
        if (present_this) {
            uint64_t t_sim = xex_timebase();
            uint64_t t_render;
            int skip_present = 0; /* v247: quadro estatico */
            /* v120: menu estatico nao re-renderiza (memcpy de tela
             * cheia = 8,22 ms/quadro no console, log v119); so
             * quando selecao/idioma/flash mudam. Present continua
             * todo quadro (Guide/paridade). */
            /* v191: cena nao amplia p/ o fb (present direto) */
            rb4_scene_set_direct_present(
                g_game.state == RB4_STATE_CENA);
            {
                static int menu_key = -1;
                /* v247 desempenho: quadro estatico (menu/
                 * pausa/seletor parados) nao reescreve o
                 * front buffer depois que os dois buffers
                 * ja tem o mesmo quadro; o swap continua
                 * todo quadro (Guide/paridade). */
                static int static_presents;
                int key = -1;
                /* v126: personagens/config/seletor estaticos tambem
                 * nao re-renderizam (memcpy tela cheia/quadro). */
                /* v137: aviso/flash entram como booleanos na chave
                 * (imagem estatica; anular re-renderizava tela
                 * cheia todo quadro por ate 2 s). */
                {
                    /* v136: namespaces largos -- hash de medalhas
                     * do seletor (22 bits) invadia pausa/game
                     * over e podia manter o quadro velho. */
                    if (g_game.state == RB4_STATE_MENU &&
                        !g_game.menu_intro_active)
                        key = 1000000 + g_game.menu_sel * 10 + g_game.language;
                    /* v169: abertura do menu anima: key=-1
                     * re-renderiza todo quadro ate ela acabar. */
                    else if (g_game.state == RB4_STATE_PERSONAGENS)
                        key = 2000000 + g_game.char_cursor * 100 +
                              g_game.character * 10 + g_game.language;
                    else if (g_game.state == RB4_STATE_CONFIG)
                        key = 3000000 + g_game.config_cursor * 1000 +
                              g_game.music_on * 100 + g_game.sound_on * 10 +
                              g_game.controls_alt + g_game.language * 10000;
                    else if (g_game.state == RB4_STATE_SELETOR) {
                        int mi, med = 0;
                        /* v126: hash mascarado (antes transbordava
                         * int, chave negativa e seletor
                         * re-renderizava todo quadro com medalhas) */
                        for (mi = 0; mi < RB4_LEVEL_COUNT; mi++)
                            med = (med * 31 + g_game.medals[mi]) & 0x3FFFFF;
                        key = 10000000 + g_game.selector_world * 100000 +
                              g_game.selector_cursor * 1000 +
                              g_game.unlocked_levels * 10 + g_game.language +
                              g_game.selector_notice * 1000000 + med;
                    }
                    /* v135: pausa/game over estaticos tambem (cena
                     * congelada; so cursor/som/texto mudam). */
                    else if (g_game.state == RB4_STATE_PAUSA)
                        key = 20000000 + g_game.current_level * 100 +
                              g_game.pause_cursor * 10 +
                              g_game.sound_on + g_game.language * 10000;
                    else if (g_game.state == RB4_STATE_GAMEOVER)
                        key = 30000000 + g_game.current_level * 100 +
                              g_game.controls_alt + g_game.language * 10;
                    if (key >= 0)
                        /* v141: flash inclui o item confirmado;
                         * na pausa, confirmar som e outro item em
                         * <0,25 s mantinha o verde no item errado
                         * (chave nao mudava, sem re-render). */
                        key += (g_game.confirm_flash_t > 0.0f
                                    ? 500000 + g_game.confirm_cursor * 100
                                    : 0) +
                               (g_game.selector_notice_t > 0.0f ? 250000 : 0);
                }
                /* v135: Guide aberto mantem o ultimo quadro no
                 * fb; present continua todo quadro (composto
                 * atras do overlay), sem re-renderizar. */
                if (guide) {
                    menu_key = -1;
                    static_presents = 0;
                } else if (key < 0 || key != menu_key) {
                    rb4_render(&g_game);
                    menu_key = key;
                    static_presents = 0;
                } else if (static_presents >= 2) {
                    skip_present = 1;
                }
                if (!skip_present &&
                    g_game.state != RB4_STATE_CENA)
                    static_presents++;
            }
            t_render = xex_timebase();
            /* v191: cena apresenta 854x480 direto, pulando a
             * reescrita nos periodos de repeticao; fora de cena
             * (ou sem pixels) o present do fb de sempre. */
            if (g_game.state == RB4_STATE_CENA) {
                int sw = 0, sh = 0;
                const uint32_t *spx = rb4_scene_pixels(&sw, &sh);
                if (!present_cena(f, spx, sw, sh,
                                  rb4_scene_frame()))
                    present_fb(f, g_game.fb);
            } else {
                cena_present_reset();
                if (!skip_present)
                    present_fb(f, g_game.fb);
            }
            xex_video_present();
            {
                /* v129: present medido sem o audio_fill (antes
                 * inflava o log); audio_fill tambem com Guide
                 * aberto, senao a fila drena e fica silencio.
                 * v134: exceto em CENA -- a simulacao congela
                 * com o Guide e a trilha andava sozinha,
                 * dessincronizando audio e video da cena. */
                uint64_t t_present_end = xex_timebase();
                uint64_t t_a = t_present_end;
                if (!(guide && g_game.state == RB4_STATE_CENA))
                    audio_fill();
                stat_audio += (double)(xex_timebase() - t_a) * 1000.0 /
                              (double)freq;
                stat_present += (double)(t_present_end - t_render) *
                                1000.0 / (double)freq;
            }
            stat_sim += (double)(t_sim - work_start) * 1000.0 / (double)freq;
            stat_render += (double)(t_render - t_sim) * 1000.0 / (double)freq;
        }

        /* v124: save fora do gameplay ativo (escrita de 2
         * arquivos no pendrive). v194: ponto seguro inclui o
         * preto do wipe de fim de fase, a cena pos-vitoria e
         * o wipe-in da fase nova -- antes o progresso so
         * gravava ao sair p/ menu/pausa e desligar jogando a
         * fase seguinte perdia medalha/desbloqueio. Escrita
         * unica por progresso, sem hitch jogando. */
        if (g_game.save_dirty && rb4_save_safe_point(&g_game)) {
            /* v103: falha mantem save_dirty e tenta de novo
             * (throttle ~5 s), nao perde o registro. */
            static int save_retry_frames;
            if (save_retry_frames > 0) save_retry_frames--;
            else if (rb4_save_store(&g_game, "game:/redball4-save.txt") == 0) {
                g_game.save_dirty = 0;
                log_line("save gravado em game:/redball4-save.txt");
            } else if (rb4_save_store(&g_game,
                                      "hdd:/redball4-save.txt") == 0) {
                g_game.save_dirty = 0;
                log_line("save gravado em hdd:/redball4-save.txt "
                         "(game:/ somente leitura)");
            } else {
                save_retry_frames = 300;
                log_line("save NAO gravado (sem escrita); "
                         "tentando de novo em ~5 s");
            }
        }

        /* Caches de placement adiados: um por quadro, ja com o jogo
         * rodando (sem cache o desenho usa o blit direto).
         * v76: so em gameplay. No menu/seletor a arte da fase do
         * boot nao e mais construida (o seletor libera a arte e a
         * fase escolhida recarrega com caches); construir cache
         * grande durante o menu so disputava heap com a tela do
         * seletor, caminho da trava da v75. */
        if ((g_game.state == RB4_STATE_JOGANDO ||
             g_game.state == RB4_STATE_PAUSA ||
             g_game.state == RB4_STATE_FIM ||
             g_game.state == RB4_STATE_GAMEOVER) &&
            g_game.caches_next < g_game.level.placement_count) {
            if (rb4_build_next_cache(&g_game) == 0 &&
                g_game.state != RB4_STATE_JOGANDO &&
                g_game.state != RB4_STATE_FIM)
                /* v140: mesmo gate dos outros logs (flush no
                 * pendrive em gameplay era hitch). */
                log_stage("caches de placement prontos");
        }

        /* Estatisticas para o log: ajuda a diagnosticar travamento. */
        {
            double work_ms = (double)(xex_timebase() - work_start) *
                             1000.0 / (double)freq;
            if (present_this)
                stat_frames++;
            stat_dt += frame_dt;
            if (work_ms > stat_work_max)
                stat_work_max = work_ms;
            /* v126/v128: estatisticas periodicas so fora de
             * gameplay/fim (flush no pendrive a cada ~30 s no
             * meio da fase era hitch periodico); a janela
             * continua acumulando e fecha no proximo estado
             * seguro, sem perder o diagnostico de fps. */
            if (stat_frames >= 1800 &&
                g_game.state != RB4_STATE_JOGANDO &&
                g_game.state != RB4_STATE_FIM &&
                g_game.state != RB4_STATE_CENA) {
                snprintf(buf, sizeof(buf),
                         "%ld quadros: %.1f fps, dt medio %.2f ms, sim "
                         "%.2f ms, render %.2f ms, apresentacao %.2f ms, "
                         "audio %.2f ms, trabalho max %.2f ms, estado %d, "
                         "fase %d, cam_x %.0f, callbacks %u underruns %u",
                         stat_frames,
                         stat_dt > 0.0 ? (double)stat_frames / stat_dt : 0.0,
                         stat_dt * 1000.0 / (double)stat_frames,
                         stat_sim / (double)stat_frames,
                         stat_render / (double)stat_frames,
                         stat_present / (double)stat_frames,
                         stat_audio / (double)stat_frames,
                         stat_work_max, (int)g_game.state,
                         g_game.current_level, (double)g_game.cam_x,
                         xex_audio_callbacks(), xex_audio_underruns());
                log_line(buf);
                stat_frames = 0;
                stat_dt = 0.0;
                stat_sim = 0.0;
                stat_render = 0.0;
                stat_present = 0.0;
                stat_work_max = 0.0;
                stat_audio = 0.0;
            }
        }
        rb4_pacer_advance(&pacer, guide);
    }

    /* v124: save pendente nao se perde ao sair (v124 adiou
     * a escrita para fora do wipe, mas Back+Start nao gravava). */
    if (g_game.save_dirty) {
        if (rb4_save_store(&g_game, "game:/redball4-save.txt") == 0 ||
            rb4_save_store(&g_game, "hdd:/redball4-save.txt") == 0)
            log_line("save gravado ao sair");
    }
    log_line("saindo (Back+Start)");
    remove("game:/crash.txt");
    if (g_audio_open)
        xex_audio_close();
    rb4_audio_free(&g_audio);
    rb4_free(&g_game);
    if (g_log)
        fclose(g_log);
    return 0;
}
