/*
 * rb4.c - Motor 2D portatil do port de Red Ball 4 (ver rb4.h).
 *
 * Decisoes ligadas aos problemas relatados no teste da build 0.1.3.0:
 *  - Menu: rb4-menu-screen e desenhado em tela cheia 1280x720 a partir do
 *    asset ja carregado em memoria (sem depender de upload de textura GPU
 *    nem de fallback procedural). A selecao e um anel desenhado por cima
 *    dos botoes da propria imagem.
 *  - Travamentos: assets carregados uma unica vez, zero alocacao por
 *    quadro, timestep fixo com acumulador acompanhando o tempo real,
 *    framebuffer 1280x720 (v4 full-bleed; v3 960x540 ainda borrada), camadas estaticas
 *    pre-renderizadas em cache com spans, blend sem divisao por 255.
 *  - Colisao da ultima plataforma: circulo contra segmento em qualquer
 *    direcao (x1>x2 inclusive), normal real do segmento, substeps de
 *    1/240 s para nao atravessar superficies finas/empilhadas.
 */
#include "rb4.h"
#include <errno.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}


/* v72: camera centrada em fase mais estreita que a tela (arenas de
 * chefe 960x720 e fase 50). Antes clampf(px-640,0,width-1280) com
 * limite superior negativo fazia cam_x saltar 0 -> -320 ao cruzar
 * px=640, no meio de toda luta contra chefe. */
static void update_camera_ex(Rb4Game *g, int snap)
{
    float max_x = g->level.width - (float)RB4_SCREEN_W;
    float max_y = g->level.height - (float)RB4_SCREEN_H;
    float target_y;
    /* v150/v165 (Lucas): janela visivel do zoom e
     * cam+off..cam+off+crop; fase 1 +30% (148/83, 985x554),
     * fases 2-75 +5% (30/17, 1219x686; v176 Lucas no
     * console: +10% ainda muito grande). Clamp antigo
     * escondia a bola encostada na parede esquerda/topo.
     * v171 (Lucas no console): arenas de chefe tem 960x720;
     * com recorte largo a arena ocupava so parte da largura e
     * sobravam espacos nas bordas (original: paredes/arbustos
     * colados nas bordas). Chefes ganham recorte proprio
     * 960x540 (160/90), arena preenchendo a tela sem
     * distorcer; fases normais intocadas. */
    {
        int boss_arena = g->current_level == 15 ||
                         g->current_level == 30 ||
                         g->current_level == 45 ||
                         g->current_level == 60 ||
                         g->current_level == 75;
        float zoff_x = boss_arena ? 160.0f
                       : g->current_level <= 1 ? 148.0f : 30.0f;
        float zoff_y = boss_arena ? 90.0f
                       : g->current_level <= 1 ? 83.0f : 17.0f;
        float zcrop_w = boss_arena ? 960.0f
                        : g->current_level <= 1 ? 985.0f : 1219.0f;
        float zcrop_h = boss_arena ? 540.0f
                        : g->current_level <= 1 ? 554.0f : 686.0f;
        /* margem inferior do trilho: crop-55 (chefe 540-55,
         * fases 2-75 686-55; fase 1 mantem o 600 aprovado) */
        float zbot = boss_arena ? 485.0f
                     : g->current_level <= 1 ? 600.0f : 631.0f;
        float zbot_snap = boss_arena ? 490.0f
                          : g->current_level <= 1 ? 605.0f : 636.0f;
        if (g->level.width > zcrop_w)
            g->cam_x = clampf(g->px - 640.0f, -zoff_x,
                              g->level.width - zoff_x - zcrop_w);
        else
            g->cam_x = max_x * 0.5f;
        if (g->level.height <= zcrop_h) {
            g->cam_y = max_y * 0.5f;
            return;
        }
        target_y = clampf(g->py - 400.0f, -zoff_y,
                          g->level.height - zoff_y - zcrop_h);
    /* v73: trilho viewPoints (camY = centro vertical alvo).
     * Interpola por x do jogador; ponto fora de [0,height]
     * (fases 50/69) invalida o trilho e segue o jogador.
     * O jogador nunca sai da tela: trilho clampado a uma
     * margem de 120 px em cima/baixo. */
    if (g->level.schema_version >= 73 &&
        g->level.view_point_count > 0) {
        Rb4Level *lv = &g->level;
        int i, valid = 1;
        float rail = 0.0f, f = 0.4f;
        for (i = 0; i < lv->view_point_count; i++)
            if (lv->view_points[i].cam_y < 0.0f ||
                lv->view_points[i].cam_y > lv->height)
                valid = 0;
        if (valid) {
            if (g->px <= lv->view_points[0].x) {
                rail = lv->view_points[0].cam_y;
                f = lv->view_points[0].f;
            } else if (g->px >= lv->view_points[lv->view_point_count-1].x) {
                rail = lv->view_points[lv->view_point_count-1].cam_y;
                f = lv->view_points[lv->view_point_count-1].f;
            } else {
                for (i = 0; i + 1 < lv->view_point_count; i++) {
                    Rb4ViewPoint *a = &lv->view_points[i];
                    Rb4ViewPoint *b = &lv->view_points[i+1];
                    if (g->px >= a->x && g->px <= b->x) {
                        float t = b->x > a->x
                            ? (g->px - a->x) / (b->x - a->x) : 0.0f;
                        rail = a->cam_y + (b->cam_y - a->cam_y) * t;
                        f = a->f + (b->f - a->f) * t;
                        break;
                    }
                }
            }
            target_y = clampf(rail - 360.0f, -zoff_y,
                              g->level.height - zoff_y - zcrop_h);
            /* jogador sempre visivel com margem */
            if (target_y > g->py - 120.0f) target_y = g->py - 120.0f;
            if (target_y < g->py - zbot) target_y = g->py - zbot;
            target_y = clampf(target_y, -zoff_y,
                          g->level.height - zoff_y - zcrop_h);
            if (!snap) {
                float alpha = clampf(f, 0.05f, 0.8f) * 0.30f;
                target_y = g->cam_y + (target_y - g->cam_y) * alpha;
                if (target_y > g->py - 115.0f) target_y = g->py - 115.0f; /* v155 margem zoom */
                if (target_y < g->py - zbot_snap) target_y = g->py - zbot_snap; /* v155 margem zoom */
                target_y = clampf(target_y, -zoff_y,
                          g->level.height - zoff_y - zcrop_h);
            }
        }
    }
    g->cam_y = target_y;
    }
}
static void update_camera(Rb4Game *g) { update_camera_ex(g, 0); }

static int build_caches(Rb4Game *g);
static void selector_sync_to_level(Rb4Game *g, int level);
static void v71_reset(Rb4Game *g, int full);
static void body_half(const Rb4Body *b, float *hw, float *hh);
static void body_half_g(Rb4Game *g, const Rb4Body *b, float *hw, float *hh);
static int laser_beam(Rb4Game *g, Rb4Sensor *s,
                      float *x1, float *y1, float *x2, float *y2);
static int conveyor_on(Rb4Game *g, Rb4Conveyor *c);
static int sensor_on(Rb4Game *g, Rb4Sensor *s);
static void instant_death(Rb4Game *g);
static void instant_death_kind(Rb4Game *g, int kind,
                               float contact_x, float contact_y);
static void explode_at(Rb4Game *g, float x, float y, float radius);
static void spawn_projectile_ex(Rb4Game *g, float x, float y,
                                float vx, float vy, int kind,
                                float radius, float gravity);
static int player_filter(Rb4Game *g, int cat, int mask);
static int filter_collide(Rb4Game *g, int ca, int ma, int cb, int mb);
static int v71_door_open(Rb4Game *g, const Rb4Body *b);
static int body_poly_total(Rb4Game *g, const Rb4Body *b);
static const float (*body_poly_verts(Rb4Game *g, const Rb4Body *b,
                                     int pi, int *nv))[2];
static void poly_world_vert(const Rb4Body *b, const float v[][2],
                            int i, float *x, float *y);
static int v71_goal_open(Rb4Game *g);
static void draw_disc(Rb4Game *g, float cx, float cy, float r, uint32_t color);
static void draw_line(Rb4Game *g, float x1, float y1, float x2, float y2,
                      int thick, uint32_t color);
static void build_screen_caches(Rb4Game *g);
static void build_placement_cache(Rb4Game *g, Rb4Placement *pl);
static void build_bg_caches(Rb4Game *g);
static void release_placement_sources(Rb4Game *g);
static void maybe_release_sprite_source(Rb4Game *g, int idx,
                                        int fundo_recarrega);
static int sprite_used_by_entity(Rb4Game *g, int idx);
static int load_sprite_pixels(Rb4Game *g, Rb4Sprite *sp);

static void progress(Rb4Game *g, const char *stage, int done, int total)
{
    if (g->progress_cb)
        g->progress_cb(g->progress_ctx, stage, done, total);
}

/* v155: arena reutilizavel da arte da fase. O hang 1->2
 * sobreviveu a v151 (uma fonte por vez), v152 (fonte retida
 * estilo v71), v153 (parse sem libc pesada) e v154 (sem
 * flush no pendrive na carga): o denominador comum restante
 * e a liberacao em massa dos caches/fontes da fase anterior
 * (~12 MB na fase 1, dezenas de MB nas outras) seguida de
 * dezenas de malloc grandes da fase seguinte, no alocador
 * do console. Agora toda a arte da fase (fontes acima da
 * base, caches de placement/fundo e spans) sai de blocos
 * retidos em bump allocation: trocar de fase so zera os
 * offsets, sem free/malloc grande na transicao. Blocos sao
 * alocados uma vez (crescem ate o pico da pior fase:
 * medido 48,9 MiB na fase 3, fontes+caches+spans) e nunca
 * liberados durante o jogo; se um bloco novo falhar, cai
 * para malloc comum (correto, so volta o churn). Ponteiros
 * da arena nunca sao free()ados: level_free() reconhece a
 * faixa dos blocos. Expressoes/splash residentes e telas
 * da base continuam em malloc comum, fora da arena. */
#define RB4_ARENA_CHUNK (4u * 1024u * 1024u)
#define RB4_ARENA_MAX_BLOCKS 32
static struct { unsigned char *base; size_t cap, used; }
    arena_blocks[RB4_ARENA_MAX_BLOCKS];
static int arena_nblocks;
static long arena_highwater;
static int arena_fallbacks;

static void *level_alloc(size_t n, int zero)
{
    size_t need = (n + 15u) & ~(size_t)15u;
    int i;
    void *p;
    if (need == 0) need = 16;
    for (i = 0; i < arena_nblocks; i++) {
        if (arena_blocks[i].cap - arena_blocks[i].used >= need) {
            p = arena_blocks[i].base + arena_blocks[i].used;
            arena_blocks[i].used += need;
            if (zero) memset(p, 0, n);
            return p;
        }
    }
    if (arena_nblocks < RB4_ARENA_MAX_BLOCKS) {
        size_t cap = need > RB4_ARENA_CHUNK ? need : RB4_ARENA_CHUNK;
        unsigned char *base = (unsigned char *)malloc(cap);
        if (base) {
            arena_blocks[arena_nblocks].base = base;
            arena_blocks[arena_nblocks].cap = cap;
            arena_blocks[arena_nblocks].used = need;
            arena_nblocks++;
            if (zero) memset(base, 0, n);
            return base;
        }
    }
    arena_fallbacks++;
    return zero ? calloc(1, n) : malloc(n);
}

/* v157: fonte grande de placement/fundo (land/backs) mora numa
 * arena transitoria separada, reutilizada fonte a fonte: ela so
 * precisa viver enquanto o cache dela e construido. Na v155 a
 * fonte ficava retida na arena permanente junto do cache
 * (fase 2: 15,5 MB de fontes mortas; arena usada 32,5 MB e
 * capacidade retida ~48 MB; na fase 3 o pico passava do heap
 * de 96 MiB do console). Agora a arena permanente guarda so
 * caches/spans/entidades e a transitoria guarda no maximo uma
 * fonte por vez, crescendo so quando uma fonte maior aparece.
 * O conteudo de cada cache e identico (mesma fonte, mesmo
 * build_scaled_cache): render pixel-identico. */
static unsigned char *transient_base;
static size_t transient_cap;
static int transient_pinned; /* fonte sem cache: nao reusar */
static int load_transient_next;
static int transient_fallbacks; /* v158: degradacao contada */

static void *transient_alloc(size_t n)
{
    size_t need = (n + 15u) & ~(size_t)15u;
    if (transient_pinned) return level_alloc(n, 0);
    if (need > transient_cap) {
        unsigned char *base = (unsigned char *)malloc(need);
        if (!base) {
            transient_fallbacks++;
            return level_alloc(n, 0);
        }
        free(transient_base);
        transient_base = base;
        transient_cap = need;
    }
    return transient_base;
}

/* Cache pronto: a fonte transitoria pode ser reusada pela
 * proxima (px vira NULL, sem free). Cache falhou: a fonte
 * continua necessaria p/ desenho direto, entao a transitoria
 * fica presa nesta fase e as proximas fontes vao p/ a arena
 * permanente. */
static void transient_source_done(Rb4Game *g, int idx, int cache_ok)
{
    Rb4Sprite *sp;
    if (idx < 0 || idx >= g->sprite_count) return;
    sp = &g->sprites[idx];
    if (!sp->px || (unsigned char *)sp->px != transient_base)
        return;
    if (cache_ok) sp->px = NULL;
    else transient_pinned = 1;
}

/* v164: telas cheias recarregadas (menu/personagens/config/
 * seletor) moram em blocos fixos dentro da arena transitoria,
 * ociosa fora da carga de fase, em vez de malloc de 3,6 MiB.
 * No console (heap de 96 MiB, arenas pre-alocadas de 57,5 MiB)
 * a volta fase->menu falhava no malloc da 3a tela por
 * fragmentacao (livre total bastava, buraco contiguo nao):
 * palavras do menu sumiam e o seletor caia no fundo verde
 * solido de draw_screen_bg. A transitoria comporta 6 blocos
 * de tela (3 do idioma atual + 3 do novo na troca de idioma).
 * Fora da carga de fase ela nao e usada; ao carregar fase as
 * telas sao liberadas antes (rb4_load_level) e os blocos
 * voltam para as fontes. Se a transitoria estiver pinada
 * (fonte sem cache residente) ou sem bloco livre, cai no
 * malloc de antes. As telas do boot continuam em malloc
 * (load_assets): os caches da fase 1 usam a transitoria com
 * o menu residente. */
static int level_ptr_is_arena(const void *p);
#define RB4_SCREEN_BYTES ((size_t)RB4_FB_W * RB4_FB_H * 4u)
#define RB4_SCREEN_BLOCKS 6
static int screen_block_used[RB4_SCREEN_BLOCKS];
static int load_screen_next; /* proxima carga e tela cheia */
static int screens_fail_lang = -1; /* v164: ver reload_screens */
static void *screen_block_alloc(size_t n)
{
    int i, nblocks;
    if (n != RB4_SCREEN_BYTES || transient_pinned ||
        !transient_base)
        return NULL;
    nblocks = (int)(transient_cap / RB4_SCREEN_BYTES);
    if (nblocks > RB4_SCREEN_BLOCKS) nblocks = RB4_SCREEN_BLOCKS;
    for (i = 0; i < nblocks; i++) {
        if (screen_block_used[i]) continue;
        screen_block_used[i] = 1;
        return transient_base + (size_t)i * RB4_SCREEN_BYTES;
    }
    return NULL;
}
/* Libera um ponteiro de tela: bloco da transitoria volta p/
 * reuso; malloc (boot/fallback) vai p/ free via level_free. */
static void screen_ptr_release(void *p)
{
    unsigned char *q = (unsigned char *)p;
    if (q && transient_base && q >= transient_base &&
        q < transient_base +
                (size_t)RB4_SCREEN_BLOCKS * RB4_SCREEN_BYTES &&
        (size_t)(q - transient_base) % RB4_SCREEN_BYTES == 0) {
        screen_block_used[(q - transient_base) /
                          RB4_SCREEN_BYTES] = 0;
        return;
    }
    if (!level_ptr_is_arena(p)) free(p);
}

/* v169: animacao de abertura do menu (pedido do Lucas, video
 * de referencia): SEM logo YoHoHo, SEM Facebook/Twitter/
 * sociais/selo -- cenario vazio, titulo Red Ball 4 cai/quica/
 * assenta, bolinha entra pela esquerda, quadrado pela direita
 * (girando), e so os 3 botoes atuais do menu surgem em fade.
 * Tempos medidos no video (frente-menus), sem o trecho de
 * logo/carga do original: cenario curto 0,15 s (o boot ja
 * mostra o cenario durante a carga), titulo 0,29+0,23+0,30,
 * pausa 0,16, personagens 0,26+0,33, botoes fade 0,26 junto
 * do assentamento. Total ~1,72 s. So no boot; qualquer
 * entrada pula p/ o menu final e ja vale como entrada normal.
 * Camadas segmentadas da imagem assada aprovada (gerador em
 * v169-work/gerar_abertura.py): o quadro final e a imagem
 * assada de sempre, pixel-identica. Fundo+atlas moram em 2
 * blocos da arena transitoria (pre-alocada, ociosa no menu:
 * zero heap novo, margem do menu intocada) e sao liberados
 * ao fim/pulo. Falha de asset/bloco = menu normal, sem
 * abertura (copia parcial nao trava o boot). */
#define RB4_ABERTURA_TOTAL_S 1.72f
#define RB4_ABERTURA_ATLAS_W 1280
#define RB4_ABERTURA_ATLAS_H 662
static uint32_t *abertura_fundo;
static uint32_t *abertura_atlas;
/* v175: retangulos desenhados no quadro anterior da abertura.
 * Restaurar so eles do fundo em vez de memcpy de tela cheia
 * (8,22 ms/quadro medidos no console, log v119) a cada quadro
 * da animacao. Primeiro quadro (ou relogio andando p/ tras,
 * como nos testes) restaura a tela inteira. */
static int abertura_dirty[6][4];
static int abertura_dirty_n;
static int abertura_cur[6][4];
static int abertura_cur_n;
static int abertura_frame_started;
static float abertura_last_t;

static void abertura_liberar(Rb4Game *g)
{
    if (abertura_fundo) screen_ptr_release(abertura_fundo);
    if (abertura_atlas) screen_ptr_release(abertura_atlas);
    abertura_fundo = NULL;
    abertura_atlas = NULL;
    abertura_dirty_n = 0;
    abertura_cur_n = 0;
    abertura_frame_started = 0;
    g->menu_intro_active = 0;
}

static void abertura_byteswap(uint32_t *px, long npix)
{
    const uint32_t one = 1;
    long k;
    if (*(const unsigned char *)&one != 1) return; /* PPC: BE */
    for (k = 0; k < npix; k++) {
        uint32_t v = px[k];
        px[k] = ((v & 0x000000FFu) << 24) |
                ((v & 0x0000FF00u) << 8) |
                ((v & 0x00FF0000u) >> 8) |
                ((v & 0xFF000000u) >> 24);
    }
}

static void abertura_carregar(Rb4Game *g)
{
    static const char *const atlas_nomes[3] = {
        "rb4-menu-abertura-pt", "rb4-menu-abertura-es",
        "rb4-menu-abertura-en"
    };
    char path[1024];
    int lang = g->language;
    long fundo_bytes = (long)RB4_SCREEN_BYTES;
    long atlas_bytes = (long)RB4_ABERTURA_ATLAS_W *
                       RB4_ABERTURA_ATLAS_H * 4L;
    abertura_liberar(g);
    g->menu_intro_t = 0.0f;
    if (lang < 0 || lang > 2) lang = RB4_LANG_PT;
    progress(g, "abertura-menu", 0, 1);
    abertura_fundo = (uint32_t *)screen_block_alloc(
        (size_t)fundo_bytes);
    /* atlas < tela cheia: mesmo bloco fixo da transitoria */
    abertura_atlas = (uint32_t *)screen_block_alloc(
        RB4_SCREEN_BYTES);
    if (!abertura_fundo || !abertura_atlas) {
        abertura_liberar(g);
        return;
    }
    snprintf(path, sizeof(path),
             "%s/redball4/assets/rb4-menu-abertura-fundo.argb",
             g->base_dir);
    if (rb4_load_argb_file(path, abertura_fundo, fundo_bytes) != 0) {
        abertura_liberar(g);
        return;
    }
    snprintf(path, sizeof(path), "%s/redball4/assets/%s.argb",
             g->base_dir, atlas_nomes[lang]);
    if (rb4_load_argb_file(path, abertura_atlas, atlas_bytes) != 0) {
        abertura_liberar(g);
        return;
    }
    abertura_byteswap(abertura_fundo, fundo_bytes / 4);
    abertura_byteswap(abertura_atlas, atlas_bytes / 4);
    g->menu_intro_active = 1;
    progress(g, "abertura-menu-pronta", 1, 1);
}

static int level_ptr_is_arena(const void *p)
{
    const unsigned char *q = (const unsigned char *)p;
    int i;
    if (!q) return 0;
    if (transient_base && q >= transient_base &&
        q < transient_base + transient_cap)
        return 1;
    for (i = 0; i < arena_nblocks; i++)
        if (q >= arena_blocks[i].base &&
            q < arena_blocks[i].base + arena_blocks[i].cap)
            return 1;
    return 0;
}

/* free() seguro para ponteiros da arte da fase: arena vira
 * no-op (o bloco e reutilizado na proxima fase). */
static void level_free(void *p)
{
    if (!level_ptr_is_arena(p)) free(p);
}

/* Zera os offsets: a arte da fase anterior deixa de existir
 * sem nenhum free. Chamado por free_level_art. */
static void level_arena_reset(void)
{
    long used = 0;
    int i;
    for (i = 0; i < arena_nblocks; i++) {
        used += (long)arena_blocks[i].used;
        arena_blocks[i].used = 0;
    }
    if (used > arena_highwater) arena_highwater = used;
}

long rb4_level_arena_highwater(void)
{
    long used = 0;
    int i;
    for (i = 0; i < arena_nblocks; i++)
        used += (long)arena_blocks[i].used;
    return used > arena_highwater ? used : arena_highwater;
}

int rb4_level_arena_fallbacks(void) { return arena_fallbacks; }

/* v158: observabilidade das arenas (antes silenciosa no
 * console): capacidade retida total, tamanho da transitoria
 * e contadores de degradacao. So leitura, sem efeito. */
long rb4_level_arena_capacity(void)
{
    long cap = 0;
    int i;
    for (i = 0; i < arena_nblocks; i++)
        cap += (long)arena_blocks[i].cap;
    return cap;
}
long rb4_transient_capacity(void) { return (long)transient_cap; }
int rb4_transient_pinned(void) { return transient_pinned; }
int rb4_transient_fallbacks(void) { return transient_fallbacks; }

/* v158: pre-aloca no boot os dois blocos gigantes em bloco
 * unico cada, para a transicao 1->2 (e qualquer troca de
 * fase) nao fazer malloc grande nem crescer o heap depois
 * do gameplay -- a variavel restante do hang apos
 * "etapa fase (2/75)". Tamanhos medidos no harness das 75
 * fases (leve e normal, mesmos pixels): arena permanente
 * usada pico 35.641 KiB, capacidade retida em chunks
 * 42.612 KiB; maior fonte transitoria 21.278 KiB (fase 3).
 * Bloco unico elimina as caudas mortas dos chunks de 4 MiB
 * e o first-fit fragmentando bloco gigante. Falha de
 * malloc nao derruba o boot: segue o crescimento atual e
 * o log de etapas registra o resultado. */
#define RB4_ARENA_PREALLOC (36u * 1024u * 1024u)
#define RB4_TRANSIENT_PREALLOC (22u * 1024u * 1024u - 512u * 1024u)
static void arena_prealloc(Rb4Game *g)
{
    int ok = 0;
    progress(g, "arena-prealloc", 0, 2);
    if (arena_nblocks == 0) {
        unsigned char *base =
            (unsigned char *)malloc(RB4_ARENA_PREALLOC);
        if (base) {
            arena_blocks[0].base = base;
            arena_blocks[0].cap = RB4_ARENA_PREALLOC;
            arena_blocks[0].used = 0;
            arena_nblocks = 1;
            ok++;
        }
    } else ok++;
    if (transient_cap < RB4_TRANSIENT_PREALLOC) {
        unsigned char *base =
            (unsigned char *)malloc(RB4_TRANSIENT_PREALLOC);
        if (base) {
            free(transient_base);
            transient_base = base;
            transient_cap = RB4_TRANSIENT_PREALLOC;
            ok++;
        }
    } else ok++;
    progress(g, "arena-prealloc-pronta", ok, 2);
}

/* Telas cheias por idioma: retorna o idioma do asset, ou -1 se nao
 * for tela cheia. So as do idioma atual sao lidas do disco. */
/* Telas do seletor de fases (v7): rb4-seletor-m{1,2,3}-{pt,es,en}.
 * Nenhuma e carregada na abertura (9 telas cheias = 33 MB, a causa
 * do travamento da v4/v5); so a do mundo/idioma atual entra na
 * memoria ao abrir o seletor, e e liberada ao trocar. */
static int selector_screen_of(const char *name, int *world, int *lang)
{
    if (strncmp(name, "rb4-seletor-m", 13) != 0) return 0;
    if (name[13] < '1' || name[13] > '5' || name[14] != '-') return 0;
    if (strcmp(name + 15, "pt") == 0) *lang = RB4_LANG_PT;
    else if (strcmp(name + 15, "es") == 0) *lang = RB4_LANG_ES;
    else if (strcmp(name + 15, "en") == 0) *lang = RB4_LANG_EN;
    else return 0;
    *world = name[13] - '1';
    return 1;
}

/* v151: ao carregar uma fase, a tela do seletor (3,52 MiB) nao
 * fica residente disputando heap com a arte/caches da fase
 * (comportamento v74-v122). O marcador e invalidado, entao
 * ensure_selector_screen recarrega a tela ao voltar ao seletor.
 * Telas de menu NAO sao liberadas aqui: o reload delas
 * dispararia dentro do gameplay. */
static void release_selector_screen(Rb4Game *g)
{
    int i, w, l;
    for (i = 0; i < g->sprite_count; i++) {
        Rb4Sprite *sp = &g->sprites[i];
        if (!selector_screen_of(sp->name, &w, &l)) continue;
        screen_ptr_release(sp->px); /* v164 */
        screen_ptr_release(sp->scaled);
        sp->px = NULL;
        sp->scaled = NULL;
        sp->scaled_w = sp->scaled_h = 0;
    }
    g->selector_world_loaded = -1;
    g->selector_lang_loaded = -1;
}

/* v151: fonte grande de placement/fundo nao e lida junto com
 * todas as outras em load_level (fase 2: 8 fontes, 15,3 MB
 * retidos antes de qualquer cache; land1 sozinha 8,4 MB).
 * Ela so entra na hora de construir o cache dela e sai logo
 * depois (build_caches agrupado por sprite / build_bg_caches),
 * uma coisa grande por vez, como na v71. Nao adia quem precisa
 * da fonte residente no gameplay: sprite de entidade/chefe e
 * placement minusculo (desenho direto, sem cache). Sprite sem
 * placement nem fundo continua lido em load_level, como antes. */
static int sprite_source_deferred(Rb4Game *g, int idx)
{
    Rb4Level *lv = &g->level;
    int i, tem_placement = 0;
    if (idx < g->base_sprite_count || idx >= g->sprite_count)
        return 0;
    if (sprite_used_by_entity(g, idx))
        return 0;
    for (i = 0; i < lv->placement_count; i++) {
        Rb4Placement *pl = &lv->placements[i];
        if (pl->sprite != idx) continue;
        tem_placement = 1;
        if (pl->w < 24.0f && pl->h < 24.0f &&
            pl->repeat_x <= 0.0f)
            return 0; /* minusculo: desenho direto usa a fonte */
    }
    if (tem_placement)
        return 1;
    return lv->background.present &&
           (idx == lv->background.back1_sprite ||
            idx == lv->background.back2_sprite);
}

static int screen_language_of(const char *name)
{
    static const char *const bases[3] = {
        "rb4-menu-screen", "rb4-tela-personagens", "rb4-tela-config"
    };
    int i;
    for (i = 0; i < 3; i++) {
        size_t n = strlen(bases[i]);
        if (strncmp(name, bases[i], n) == 0) {
            if (name[n] == '\0') return RB4_LANG_PT;
            if (strcmp(name + n, "-es") == 0) return RB4_LANG_ES;
            if (strcmp(name + n, "-en") == 0) return RB4_LANG_EN;
        }
    }
    return -1;
}

/* v158: libera as 3 telas cheias de menu/personagens/config
 * do idioma residente (3 x 3.600 KiB = 10.800 KiB) ao sair
 * para seletor/gameplay. Nenhum estado de gameplay (pausa,
 * fim, game over, cena) desenha essas telas; a volta ao
 * menu/personagens/config recarrega via reload_screens,
 * ja com a arte da fase liberada pelo seletor. Sentinela
 * screens_language = -2: "liberadas" (o gatilho do render
 * so dispara nos estados de menu, nunca no gameplay).
 * v164: SEM retorno antecipado no -2. Um reload parcial
 * (falha numa das 3 telas) deixava telas residentes com
 * screens_language = -2 e o retorno antecipado nunca as
 * liberava: elas disputavam heap com a tela do seletor,
 * que falhava e caia no fundo verde solido (foto do Lucas
 * na v162). Liberar de verdade tambem rearma a tentativa
 * de reload (screens_fail_lang) uma vez na volta ao menu. */
static void release_menu_screens(Rb4Game *g)
{
    int i;
    for (i = 0; i < g->sprite_count; i++) {
        Rb4Sprite *sp = &g->sprites[i];
        if (screen_language_of(sp->name) < 0) continue;
        screen_ptr_release(sp->px); /* v164 */
        screen_ptr_release(sp->scaled);
        sp->px = NULL;
        sp->scaled = NULL;
        sp->scaled_w = sp->scaled_h = 0;
    }
    g->screens_language = -2;
    screens_fail_lang = -1; /* v164 */
}

/* Divisao por 255 sem instrucao de divisao (carissima no PPC in-order):
 * aproximacao exata para valores ate 255*255. */
static inline unsigned int div255(unsigned int v)
{
    v += 128;
    return (v + (v >> 8)) >> 8;
}

/* Blend alfa de um pixel ARGB sobre outro (destino opaco). */
static inline uint32_t blend_px(uint32_t d, uint32_t s)
{
    unsigned int a = s >> 24;
    unsigned int ia;
    if (a == 0) return d;
    if (a == 255) return s;
    ia = 255 - a;
    return 0xFF000000u |
           (div255(((s >> 16) & 0xFF) * a + ((d >> 16) & 0xFF) * ia) << 16) |
           (div255(((s >> 8) & 0xFF) * a + ((d >> 8) & 0xFF) * ia) << 8) |
           div255((s & 0xFF) * a + (d & 0xFF) * ia);
}

/* v164 frente-fps: blend kind2 empacotado. So para spans kind2,
 * onde span_kind garante alfa 1..254 (sem os desvios a==0/255 do
 * blend_px). R e B em lanes de 16 bits: cada lane soma no maximo
 * 255*255=65025<65536, sem carry entre lanes; o div255 empacotado
 * mascara o vazamento do >>8 entre lanes e e exato (mesmo
 * arredondamento do blend_px, pixel-identico). G escalar.
 * Loop PPC: ~31 instrucoes/px contra ~42 do blend_px inline. */
static inline uint32_t blend_px2(uint32_t d, uint32_t s)
{
    unsigned int a = s >> 24, ia = 255u - a;
    uint32_t rb = (s & 0x00FF00FFu) * a + (d & 0x00FF00FFu) * ia;
    unsigned int g = ((s >> 8) & 0xFFu) * a + ((d >> 8) & 0xFFu) * ia;
    rb += 0x00800080u;
    rb += (rb >> 8) & 0x00FF00FFu;
    rb = (rb >> 8) & 0x00FF00FFu;
    return 0xFF000000u | rb | (div255(g) << 8);
}

/* v164 frente-fps: copia de span kind1 sem chamar memcpy por span
 * (2,5-9,9 mil spans/quadro; o memcpy do newlib custa ~2,75
 * instrucoes/px no loop de 16 B + setup por chamada, e cai para
 * loop de bytes em spans curtos). Alinhado em 8 B: pares de 64
 * bits (~1,5 instrucao/px); paridade diferente entre origem e
 * destino: palavras desenroladas. Pixel-identico ao memcpy.
 * Inline dentro de draw_cache_spans/draw_placement_clip, que ja
 * sao no-tree-vectorize (auditar VMX no ELF, como na v162). */
static inline void span_copy_px(uint32_t *dst, const uint32_t *src, int n)
{
    int x = 0;
    if (n <= 0) return;
    if ((((uintptr_t)dst | (uintptr_t)src) & 7u) == 0) {
        /* v253: grupos de 16 (metade das voltas do loop);
         * mesmos pares de 64 bits, pixel-identico. */
        for (; x + 16 <= n; x += 16) {
            uint64_t a, b, c, e, f, g2, h, i2;
            memcpy(&a, src + x, 8);
            memcpy(&b, src + x + 2, 8);
            memcpy(&c, src + x + 4, 8);
            memcpy(&e, src + x + 6, 8);
            memcpy(&f, src + x + 8, 8);
            memcpy(&g2, src + x + 10, 8);
            memcpy(&h, src + x + 12, 8);
            memcpy(&i2, src + x + 14, 8);
            memcpy(dst + x, &a, 8);
            memcpy(dst + x + 2, &b, 8);
            memcpy(dst + x + 4, &c, 8);
            memcpy(dst + x + 6, &e, 8);
            memcpy(dst + x + 8, &f, 8);
            memcpy(dst + x + 10, &g2, 8);
            memcpy(dst + x + 12, &h, 8);
            memcpy(dst + x + 14, &i2, 8);
        }
        for (; x + 8 <= n; x += 8) {
            uint64_t a, b, c, e;
            memcpy(&a, src + x, 8);
            memcpy(&b, src + x + 2, 8);
            memcpy(&c, src + x + 4, 8);
            memcpy(&e, src + x + 6, 8);
            memcpy(dst + x, &a, 8);
            memcpy(dst + x + 2, &b, 8);
            memcpy(dst + x + 4, &c, 8);
            memcpy(dst + x + 6, &e, 8);
        }
    } else {
        for (; x + 4 <= n; x += 4) {
            dst[x] = src[x];
            dst[x + 1] = src[x + 1];
            dst[x + 2] = src[x + 2];
            dst[x + 3] = src[x + 3];
        }
    }
    for (; x < n; x++) dst[x] = src[x];
}

/* ------------------------------------------------------------------ */
/* Leitura de arquivos / JSON minimo                                   */
/* ------------------------------------------------------------------ */

#include "rb4_pack.inc" /* v247: dados em 4 pacotes .pak */

static char *read_entire_file(const char *path, long *out_len)
{
    Rb4File *f = rb4_fopen(path);
    long len;
    char *buf;
    if (!f) return NULL;
    len = rb4_fsize(f);
    if (len < 0) { rb4_fclose(f); return NULL; }
    buf = (char *)malloc((size_t)len + 1);
    if (!buf) { rb4_fclose(f); return NULL; }
    if (len > 0 && rb4_fread(buf, 1, (size_t)len, f) != (size_t)len) {
        free(buf); rb4_fclose(f); return NULL;
    }
    rb4_fclose(f);
    buf[len] = '\0';
    if (out_len) *out_len = len;
    return buf;
}

/* v153: parse da fase sem libc pesada. O log da v152 (leve
 * normal) parou entre fase-liberou e fase-parse: a janela e
 * so o parse do JSON da fase 2, logo depois da liberacao em
 * massa da arte da fase 1 (~12,2 MB). O parse chamava
 * snprintf + strtod do newlib milhares de vezes (strtod usa
 * _dtoa_r e pode alocar); a fase 1, mais leve e com outro
 * estado de heap, passava. Agora o padrao "\"key\"" e montado
 * a mao e o numero decimal e lido por codigo proprio
 * limitado, sem malloc/locale: mantissa inteira exata em
 * double (ate 15 digitos) dividida por potencia de dez exata
 * (ate 10^22), mesmo arredondamento do strtod para os
 * numeros dos JSONs das fases. Sem IO, sem alocacao. */
static int json_pat(char *pat, size_t cap, const char *key)
{
    size_t n = strlen(key), i;
    if (n + 3 > cap) return 0;
    pat[0] = '"';
    for (i = 0; i < n; i++) pat[1 + i] = key[i];
    pat[1 + n] = '"';
    pat[2 + n] = '\0';
    return 1;
}

/* Chave de vertice "v<0..15>x|y" sem snprintf (v153). */
static void json_vert_key(char *out, int i, char axis)
{
    out[0] = 'v';
    if (i >= 10) {
        out[1] = (char)('0' + i / 10);
        out[2] = (char)('0' + i % 10);
        out[3] = axis;
        out[4] = '\0';
    } else {
        out[1] = (char)('0' + i);
        out[2] = axis;
        out[3] = '\0';
    }
}

static double json_parse_number(const char *p)
{
    static const double pow10_[23] = {
        1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9,
        1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18,
        1e19, 1e20, 1e21, 1e22
    };
    double mant = 0.0;
    int neg = 0, digits = 0, frac = 0, exp10 = 0, exp_neg = 0;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (*p == '-' || *p == '+') { neg = *p == '-'; p++; }
    while (*p >= '0' && *p <= '9') {
        if (digits < 15) { mant = mant * 10.0 + (*p - '0'); digits++; }
        else exp10++;
        p++;
    }
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9') {
            if (digits < 15) {
                mant = mant * 10.0 + (*p - '0');
                digits++; frac++;
            }
            p++;
        }
    }
    if (*p == 'e' || *p == 'E') {
        int e = 0;
        p++;
        if (*p == '-' || *p == '+') { exp_neg = *p == '-'; p++; }
        while (*p >= '0' && *p <= '9') {
            if (e < 400) e = e * 10 + (*p - '0');
            p++;
        }
        exp10 += exp_neg ? -e : e;
    }
    exp10 -= frac;
    while (exp10 > 22) { mant *= 1e22; exp10 -= 22; }
    while (exp10 < -22) { mant /= 1e22; exp10 += 22; }
    if (exp10 > 0) mant *= pow10_[exp10];
    else if (exp10 < 0) mant /= pow10_[-exp10];
    return neg ? -mant : mant;
}

/* Procura "key" a partir de `from` e le o numero apos ':'. */
static int json_number_after(const char *from, const char *key, float *out)
{
    char pat[64];
    const char *p;
    if (!json_pat(pat, sizeof(pat), key)) return 0;
    /* v192: exige ':' logo apos a chave -- o valor string
     * "j2" de j2Name casava com a chave j2 da gear da
     * fase 9 e lia o numero do campo seguinte (0). */
    p = from;
    while ((p = strstr(p, pat)) != NULL) {
        const char *q = p + strlen(pat);
        while (*q == ' ' || *q == '\t') q++;
        if (*q == ':') {
            *out = (float)json_parse_number(q + 1);
            return 1;
        }
        p += strlen(pat);
    }
    return 0;
}

/* Itera objetos planos { ... } de uma lista "key": [ {...}, {...} ].
 * Chama cb(obj_texto, ctx) para cada objeto. Objetos nao podem ter
 * chaves aninhadas (vale para terrain/coins/crates/artReference). */
typedef void (*Rb4ObjCb)(const char *obj, void *ctx);
static void json_each_object(const char *json, const char *key,
                             Rb4ObjCb cb, void *ctx)
{
    char pat[64];
    const char *p;
    if (!json_pat(pat, sizeof(pat), key)) return;
    p = strstr(json, pat);
    if (!p) return;
    p = strchr(p, '[');
    if (!p) return;
    p++;
    while (*p) {
        const char *start, *end;
        static char tmp[2048]; /* v121: fora da stack (1 MB) */
        size_t n;
        while (*p && *p != '{' && *p != ']') p++;
        if (*p != '{') break;
        start = p;
        end = strchr(start, '}');
        if (!end) break;
        n = (size_t)(end - start + 1);
        if (n >= sizeof(tmp)) n = sizeof(tmp) - 1;
        memcpy(tmp, start, n);
        tmp[n] = '\0';
        cb(tmp, ctx);
        p = (char *)end + 1;
    }
}

static int ensure_sprite(Rb4Game *g, const char *name, int aw, int ah);
static float json_num_or(const char *obj, const char *key, float def);
static int json_string_after(const char *obj, const char *key,
                             char *out, int out_len);
static Rb4Game *v71_ctx_game;
static void obj_segment(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Segment *s;
    if (lv->segment_count >= RB4_MAX_SEGMENTS) return;
    s = &lv->segments[lv->segment_count];
    s->depth = 520.0f;
    s->kind = 0;
    s->is_bridge = 0;
    if (json_number_after(obj, "x1", &s->x1) &&
        json_number_after(obj, "y1", &s->y1) &&
        json_number_after(obj, "x2", &s->x2) &&
        json_number_after(obj, "y2", &s->y2)) {
        float v;
        if (json_number_after(obj, "depth", &v)) s->depth = v;
        if (json_number_after(obj, "kind", &v)) s->kind = (int)v;
        if (json_number_after(obj, "bridge", &v)) s->is_bridge = v != 0.0f;
        s->cat = (int)json_num_or(obj, "cat", 0.0f);
        s->mask = (int)json_num_or(obj, "mask", 0.0f);
        s->one_side = (int)json_num_or(obj, "oneSide", 0.0f);
        s->z = (int)json_num_or(obj, "z", 0.0f);
        s->minx = s->x1 < s->x2 ? s->x1 : s->x2;
        s->maxx = s->x1 > s->x2 ? s->x1 : s->x2;
        s->miny = s->y1 < s->y2 ? s->y1 : s->y2;
        s->maxy = s->y1 > s->y2 ? s->y1 : s->y2;
        /* v161 frenteC (auditoria v160, fases 31/41): a borda
         * inferior dos poligonos land fica abaixo do frame e
         * virava chao andavel embaixo do mapa (cair no fosso
         * pousava sem perder vida e dava bypass ate o goal).
         * No original cair no fosso e sair do frame e morrer
         * (py > height+90). Segmento inteiramente abaixo da
         * altura da fase e face inferior: nao entra na
         * colisao. Superficies baixas legitimas (miny <=
         * height) ficam intactas. */
        if (s->miny > lv->height + 0.5f) return;
        lv->segment_count++;
    }
}

static void obj_coin(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Coin *c;
    float v = 1.0f;
    if (lv->coin_count >= RB4_MAX_COINS) return;
    c = &lv->coins[lv->coin_count];
    if (json_number_after(obj, "x", &c->x) &&
        json_number_after(obj, "y", &c->y)) {
        json_number_after(obj, "value", &v);
        c->value = (int)v;
        c->taken = 0;
        c->z = (int)json_num_or(obj, "z", 0.0f);
        c->ach_id = (int)json_num_or(obj, "achId", 0.0f);
        lv->coin_count++;
    }
}

static void obj_crate(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Crate *c;
    if (lv->crate_count >= RB4_MAX_CRATES) return;
    c = &lv->crates[lv->crate_count];
    memset(c, 0, sizeof(*c));
    c->w = 85.0f; c->h = 86.0f;
    if (json_number_after(obj, "x", &c->init_x) &&
        json_number_after(obj, "y", &c->init_y)) {
        json_number_after(obj, "w", &c->w);
        json_number_after(obj, "h", &c->h);
        c->x = c->init_x;
        c->y = c->init_y;
        c->sprite = -1;
        {
            char nm[48] = "";
            if (json_string_after(obj, "asset", nm, sizeof(nm)) && nm[0] &&
                v71_ctx_game)
                c->sprite = ensure_sprite(v71_ctx_game, nm,
                    (int)json_num_or(obj, "aw", 0.0f),
                    (int)json_num_or(obj, "ah", 0.0f));
        }
        c->draw_w = json_num_or(obj, "drawW", c->w);
        c->draw_h = json_num_or(obj, "drawH", c->h);
        c->dx = json_num_or(obj, "dx", 0.5f);
        c->dy = json_num_or(obj, "dy", 0.5f);
        c->z = (int)json_num_or(obj, "z", 0.0f);
        c->density = json_num_or(obj, "density", 0.3f);
        c->frc = json_num_or(obj, "frc", 0.7f);
        c->rst = json_num_or(obj, "rst", 0.0f);
        c->cat = (int)json_num_or(obj, "cat", 1.0f);
        c->mask = (int)json_num_or(obj, "mask", 65535.0f);
        lv->crate_count++;
        lv->has_crate = 1;
        if (lv->crate_count == 1) {
            lv->crate_init_x = c->init_x;
            lv->crate_init_y = c->init_y;
            lv->crate_w = c->w;
            lv->crate_h = c->h;
        }
    }
}

/* String JSON simples: "key": "valor" -> copia para out. */
static int json_string_after(const char *obj, const char *key,
                             char *out, int out_len)
{
    char pat[64];
    const char *p;
    int i = 0;
    if (!json_pat(pat, sizeof(pat), key)) return 0;
    /* v225: exige ':' logo apos a chave e valor string
     * (simetrico ao v192 em json_number_after); sem isso
     * um valor igual ao nome da chave, ou campo numero,
     * lia a proxima string do objeto. */
    p = obj;
    for (;;) {
        const char *q;
        p = strstr(p, pat);
        if (!p) return 0;
        q = p + strlen(pat);
        while (*q == ' ' || *q == '\t') q++;
        if (*q == ':') {
            q++;
            while (*q == ' ' || *q == '\t') q++;
            if (*q == '"') { p = q + 1; break; }
            return 0;
        }
        p += strlen(pat);
    }
    while (p[i] && p[i] != '"' && i < out_len - 1) {
        out[i] = p[i];
        i++;
    }
    out[i] = '\0';
    return 1;
}

static float json_num_or(const char *obj, const char *key, float def)
{
    float v;
    return json_number_after(obj, key, &v) ? v : def;
}

/* Correcao interna pos-v158 (crash da fase 2 reproduzido no
 * Xenia): o GCC 16.2 PPC -O3 gerava strcmp(NULL, ...) a partir
 * do 3o termo das cadeias ternarias de strcmp dentro das
 * funcoes grandes obj_enemy (behavior, rb4.c:832) e obj_body
 * (system) -- no ELF da v158 seletor-testes, "li r3,0" antes
 * do bl strcmp em 0x8205d7c8/0x8205b96c, com os 2 primeiros
 * termos corretos (addi r3,r1,...). A fase 1 nao tem inimigos
 * nem bodies; a fase 2 tem behavior "roll" (nem static nem
 * ram), entao caia no strcmp(NULL,"ach"). O mapeamento fica
 * em funcoes separadas noinline, com semantica identica a das
 * cadeias originais. Nao reinlinar nem voltar a cadeia
 * ternaria sem auditar o ELF gerado (nenhum strcmp com o
 * primeiro argumento materializado como 0). */
#if defined(__GNUC__)
#define RB4_NOINLINE __attribute__((noinline))
#else
#define RB4_NOINLINE
#endif
/* v191 (auditoria mundo 5): default silencioso do parser vira
 * contador interno (teste/log), sem elemento visual novo. */
static long rb4_parse_unknowns = 0;
long rb4_parse_unknown_count(void) { return rb4_parse_unknowns; }
static RB4_NOINLINE int enemy_behavior_from_name(const char *beh)
{
    if (strcmp(beh, "static") == 0) return RB4_BEHAVIOR_STATIC;
    if (strcmp(beh, "ram") == 0) return RB4_BEHAVIOR_RAM;
    if (strcmp(beh, "ach") == 0) return RB4_BEHAVIOR_ROLL; /* v107 */
    if (strcmp(beh, "ninja") == 0) return RB4_BEHAVIOR_NINJA;
    if (strcmp(beh, "bomb") == 0) return RB4_BEHAVIOR_BOMB;
    if (strcmp(beh, "alienLaser") == 0) return RB4_BEHAVIOR_ALIEN;
    if (strcmp(beh, "boomChase") == 0) return RB4_BEHAVIOR_BOOM;
    if (strcmp(beh, "roll") != 0 && beh[0]) rb4_parse_unknowns++;
    return RB4_BEHAVIOR_ROLL;
}
static RB4_NOINLINE int system_from_name(const char *sys)
{
    if (strcmp(sys, "button") == 0) return 1;
    if (strcmp(sys, "presser") == 0) return 2;
    if (strcmp(sys, "auto") == 0) return 3;
    if (sys[0]) rb4_parse_unknowns++;
    return 0;
}

/* v161 Frente A (preventivo, auditoria v160): as cadeias
 * ternarias de strcmp restantes -- tipo de inimigo, hazard,
 * special, targetKind de button link e ancoras de background
 * -- sao o mesmo padrao que o GCC 16.2 PPC -O3 compilou errado
 * em behavior/system (strcmp(NULL,...) do 3o termo, hang 1->2).
 * Na build v159 elas compilavam corretas (auditoria de ELF com
 * 0 sitios), mas o padrao e fragil a qualquer mudanca de
 * layout. Mesmo remedio: funcoes separadas noinline com ifs
 * sequenciais, semantica identica (ordem, defaults e ate o
 * "robot" duplicado/inalcancavel do mapeamento original).
 * Nao reinlinar nem voltar a cadeia ternaria sem auditar o
 * ELF gerado de cada variante. */
static RB4_NOINLINE int enemy_type_from_name(const char *type)
{
    if (strcmp(type, "black") == 0) return RB4_ENEMY_BLACK;
    if (strcmp(type, "fly") == 0) return RB4_ENEMY_FLY;
    if (strcmp(type, "spiky") == 0) return RB4_ENEMY_SPIKY;
    if (strcmp(type, "robot") == 0) return RB4_ENEMY_ROBOT;
    if (strcmp(type, "ninja") == 0) return RB4_ENEMY_NINJA;
    if (strcmp(type, "bomb") == 0) return RB4_ENEMY_BOMB;
    if (strcmp(type, "alien") == 0) return RB4_ENEMY_ALIEN;
    if (strcmp(type, "boom") == 0) return RB4_ENEMY_BOOM;
    if (strcmp(type, "ach") == 0) return RB4_ENEMY_SQUARE;
    if (strcmp(type, "robot") == 0) return RB4_ENEMY_ROBOT;
    if (strcmp(type, "square") != 0 && type[0])
        rb4_parse_unknowns++;
    return RB4_ENEMY_SQUARE;
}
static RB4_NOINLINE int hazard_type_from_name(const char *type)
{
    if (strcmp(type, "laser") == 0) return RB4_HAZARD_LASER;
    if (strcmp(type, "saw") == 0) return RB4_HAZARD_SAW;
    if (strcmp(type, "press") == 0) return RB4_HAZARD_PRESS;
    if (strcmp(type, "lava") == 0) return RB4_HAZARD_LAVA;
    if (strcmp(type, "water") == 0) return RB4_HAZARD_WATER;
    if (strcmp(type, "spikes") != 0 && type[0])
        rb4_parse_unknowns++;
    return RB4_HAZARD_SPIKES;
}
static RB4_NOINLINE int special_type_from_name(const char *type)
{
    if (strcmp(type, "cart") == 0) return RB4_SPECIAL_CART;
    if (strcmp(type, "seesaw") == 0) return RB4_SPECIAL_SEESAW;
    if (strcmp(type, "catapult") == 0) return RB4_SPECIAL_CATAPULT;
    if (strcmp(type, "zipline") == 0) return RB4_SPECIAL_ZIPLINE;
    if (strcmp(type, "swing") == 0) return RB4_SPECIAL_SWING;
    if (strcmp(type, "windmill") == 0) return RB4_SPECIAL_WINDMILL;
    if (strcmp(type, "hammer") == 0) return RB4_SPECIAL_HAMMER;
    if (strcmp(type, "lever") == 0) return RB4_SPECIAL_LEVER;
    if (strcmp(type, "drawbridge") == 0) return RB4_SPECIAL_DRAWBRIDGE;
    if (strcmp(type, "loop") == 0) return RB4_SPECIAL_LOOP;
    if (strcmp(type, "plank") == 0) return RB4_SPECIAL_PLANK;
    if (strcmp(type, "ramp") == 0) return RB4_SPECIAL_RAMP;
    if (strcmp(type, "boulder") != 0 && type[0])
        rb4_parse_unknowns++;
    return RB4_SPECIAL_BOULDER;
}
static RB4_NOINLINE int button_target_kind_from_name(const char *tk)
{
    if (strcmp(tk, "door") == 0) return 1;
    if (strcmp(tk, "platform") == 0) return 2;
    if (strcmp(tk, "hammer") == 0) return 3;
    if (strcmp(tk, "laser") == 0) return 4;
    if (strcmp(tk, "conveer") == 0) return 5;
    if (strcmp(tk, "lift") == 0) return 6;
    if (strcmp(tk, "wheel") == 0) return 7;
    if (tk[0]) rb4_parse_unknowns++;
    return 0;
}
static RB4_NOINLINE int background_back1_anchor_from_name(const char *anch)
{
    if (strcmp(anch, "bottom") == 0) return 1;
    if (strcmp(anch, "tile") == 0) return 2;
    return 0;
}
static RB4_NOINLINE int background_back2_anchor_from_name(const char *anch)
{
    if (strcmp(anch, "top") == 0) return 0;
    if (strcmp(anch, "none") == 0) return 2;
    return 1;
}

static void obj_enemy(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Enemy *e;
    char type[24] = "square";
    if (lv->enemy_count >= RB4_MAX_ENEMIES) return;
    e = &lv->enemies[lv->enemy_count];
    memset(e, 0, sizeof(*e));
    json_string_after(obj, "type", type, sizeof(type));
    e->type = enemy_type_from_name(type);
    if (!json_number_after(obj, "x", &e->init_x) ||
        !json_number_after(obj, "y", &e->init_y))
        return;
    e->x = e->init_x;
    e->y = e->init_y;
    e->min_x = json_num_or(obj, "minX", e->x - 120.0f);
    e->max_x = json_num_or(obj, "maxX", e->x + 120.0f);
    /* v36 (video do Lucas): o quadrado rola tombando sobre as
     * quinas bem mais rapido que a patrulha antiga de 62 px/s;
     * medido no video ~210 px/s de mundo. O JSON da refacao
     * (v73) trouxe 82,5 px/s estimados (55 u/s x1,5, sem dado
     * no XML) e a media real com a pausa do tombo caia a
     * ~72 px/s: Lucas no console (v174/v175): quadrados
     * muito lentos. Fator por behavior no fim desta funcao. */
    e->speed = json_num_or(obj, "speed",
                           e->type == RB4_ENEMY_ROBOT ? 95.0f :
                           e->type == RB4_ENEMY_SQUARE ? 80.0f : 62.0f);
    e->w = json_num_or(obj, "w", 62.0f);
    e->h = json_num_or(obj, "h", 62.0f);
    if (e->type == RB4_ENEMY_SQUARE && lv->id == 1) {
        /* v38: mesmo tamanho da bola (lado = diametro novo).
         * Nas fases refeitas (v71) vale o tamanho original do JSON. */
        e->w = e->h = RB4_SQUARE_SIZE;
        e->speed = 80.0f;
    }
    e->hp = (int)json_num_or(obj, "hp",
                             e->type == RB4_ENEMY_BLACK ? 2.0f : 1.0f);
    e->hp_max = e->hp;
    e->dir = json_num_or(obj, "dir", 1.0f) < 0.0f ? -1.0f : 1.0f;
    e->phase_raw = json_num_or(obj, "phaseRaw", json_num_or(obj, "specialPhase", 0.0f));
    e->ach_id = (int)json_num_or(obj, "achId", 0.0f);
    /* v161D: laserShots convertido (alien, todos 2 hoje);
     * antes shots_left=2 fixo ignorava o dado. */
    e->shots_total = (int)json_num_or(obj, "laserShots", 2.0f);
    if (e->shots_total < 0) e->shots_total = 0;
    e->phase = e->type == RB4_ENEMY_SQUARE ? 0.0f :
               json_num_or(obj, "phase", (float)lv->enemy_count * 1.7f);
    e->roll_deg = e->roll_base_deg = 0.0f;
    e->roll_pivot_x = e->x + e->dir * e->w * 0.5f;
    e->roll_ground_y = e->y + e->h * 0.5f;
    e->roll_pause = 0.0f;
    e->vy = 0.0f; e->dropped = e->init_y >= 0.0f; /* v144 */
    e->alive = 1;
    /* v73: behavior + sprite original (canvas inteiro) */
    {
        char beh[24] = "", nm[48] = "";
        json_string_after(obj, "behavior", beh, sizeof(beh));
        /* v107: ach=cubo comum (RB4_BEHAVIOR_ROLL no helper) */
        e->behavior = enemy_behavior_from_name(beh);
        e->sprite = e->sprite2 = -1;
        if (strcmp(beh, "ach") == 0) {
            /* v107: ach e um cubo comum que concede conquista;
             * o asset achievements e so a faisca (quase
             * invisivel machucando nas fases 4/6/8/12/37/44).
             * Desenha/rola como rollbox, HP/patrulha dos dados. */
            if (v71_ctx_game)
                e->sprite = ensure_sprite(v71_ctx_game,
                    "rb4v71-rollbox-0001-rollbox-fd9c10", 155, 129);
        } else if (v71_ctx_game &&
            json_string_after(obj, "asset", nm, sizeof(nm)) && nm[0])
            e->sprite = ensure_sprite(v71_ctx_game, nm,
                (int)json_num_or(obj, "aw", 0.0f),
                (int)json_num_or(obj, "ah", 0.0f));
        nm[0] = '\0';
        if (v71_ctx_game &&
            json_string_after(obj, "asset2", nm, sizeof(nm)) && nm[0])
            e->sprite2 = ensure_sprite(v71_ctx_game, nm,
                (int)json_num_or(obj, "aw2", 0.0f),
                (int)json_num_or(obj, "ah2", 0.0f));
    }
    e->draw_w = json_num_or(obj, "drawW", e->w);
    e->draw_h = json_num_or(obj, "drawH", e->h);
    e->draw_w2 = json_num_or(obj, "drawW2", e->draw_w);
    e->draw_h2 = json_num_or(obj, "drawH2", e->draw_h);
    e->dx = json_num_or(obj, "dx", 0.5f);
    e->dy = json_num_or(obj, "dy", 0.5f);
    e->content_w = json_num_or(obj, "contentW", e->w);
    e->content_h = json_num_or(obj, "contentH", e->h);
    e->content_dx = json_num_or(obj, "contentDx", 0.0f);
    e->content_dy = json_num_or(obj, "contentDy", 0.0f);
    {   char beh2[24] = "";
        json_string_after(obj, "behavior", beh2, sizeof(beh2));
        if (strcmp(beh2, "ach") == 0) { /* v107 dims do rollbox */
            e->draw_w = 145.31f; e->draw_h = 120.94f;
            e->content_w = e->content_h = 55.31f;
        }
    }
    e->z = (int)json_num_or(obj, "z", 0.0f);
    e->flip_by_dir = (int)json_num_or(obj, "flipByDir", 0.0f);
    {   char beh3[24] = "";
        json_string_after(obj, "behavior", beh3, sizeof(beh3));
        if (strcmp(beh3, "ach") == 0) e->flip_by_dir = 0; /* v107 */
    }
    e->stompable = (int)json_num_or(obj, "stompable", 1.0f);
    e->patrol = (int)json_num_or(obj, "patrol", 1.0f);
    e->explode_radius = json_num_or(obj, "explodeRadius", 90.0f);
    e->fuse = json_num_or(obj, "fuse", 0.8f);
    e->init_dir = e->dir;
    e->home_y = e->init_y;
    e->spawn_y = e->init_y;
    e->is_minion = e->init_y < 0.0f;
    e->behavior0 = e->behavior;
    e->sprite0 = e->sprite;
    e->min_x0 = e->min_x; e->max_x0 = e->max_x;
    e->draw_w0 = e->draw_w;
    e->draw_h0 = e->draw_h;
    /* v176 frente A (Lucas: quadrados muito lentos): escala
     * a patrulha do JSON por behavior, preservando speed=0
     * (parado) e variacao entre fases. Roll/ach 82,5->180,
     * ram 105->165 (carga segue 340), ninja/bomb/boom
     * 82,5->150 (pulo do ninja 215 e perseguicao do boom
     * 155 seguem acima), alien 67,5->120.
     * v177 (Lucas vendo os videos da v176: "agora os
     * inimigos estao muito rapidos, eu disse que era so um
     * pouco, deixe eles 17% mais lentos"): fatores da v176
     * x0,83 exato, sem outro ajuste. Roll/ach 180->149,4,
     * ram 165->136,95, ninja/bomb/boom 150->124,5, alien
     * 120->99,6. Velocidades especiais que a v176 nao
     * mexeu (carga do ram 340, pulo do ninja 215,
     * perseguicao do boom 155) ficam como estavam.
     * Virar em obstaculo/patrulha e apoio nao mudam.
     * v178 (Lucas vendo o video da v177: "ainda esta
     * rapido, deixe 10% mais lento"): fatores x0,90 exato
     * so na patrulha. Roll/ach 149,4->134,46, ram
     * 136,95->123,255, ninja/bomb/boom 124,5->112,05,
     * alien 99,6->89,64. Especiais intactas.
     * v179 (Lucas vendo o video da v178: "ainda esta
     * rapido, deixe 10% mais lento"): fatores x0,90 exato
     * so na patrulha. Roll/ach 134,46->121,014, ram
     * 123,255->110,9295, ninja/bomb/boom 112,05->100,845,
     * alien 89,64->80,676. Especiais intactas. */
    if (e->speed > 0.0f) {
        float f = e->behavior == RB4_BEHAVIOR_ROLL ? 1.466829f
                : e->behavior == RB4_BEHAVIOR_RAM ? 1.056483f
                : e->behavior == RB4_BEHAVIOR_ALIEN ? 1.195236f
                : e->behavior == RB4_BEHAVIOR_STATIC ? 1.0f
                : 1.222371f;
        e->speed *= f;
    }
    e->speed0 = e->speed; /* v216: base p/ Boombox dobrar ao ver */
    lv->enemy_count++;
}

static void obj_spring(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Spring *s;
    if (lv->spring_count >= RB4_MAX_SPRINGS) return;
    s = &lv->springs[lv->spring_count];
    memset(s, 0, sizeof(*s));
    if (!json_number_after(obj, "x", &s->x) ||
        !json_number_after(obj, "y", &s->y))
        return;
    s->w = json_num_or(obj, "w", 64.0f);
    s->h = json_num_or(obj, "h", 34.0f);
    s->power = json_num_or(obj, "power", 980.0f);
    s->sprite = -1;
    {
        char nm[48] = "";
        if (v71_ctx_game &&
            json_string_after(obj, "asset", nm, sizeof(nm)) && nm[0])
            s->sprite = ensure_sprite(v71_ctx_game, nm,
                (int)json_num_or(obj, "aw", 0.0f),
                (int)json_num_or(obj, "ah", 0.0f));
    }
    s->init_x = s->x; s->init_y = s->y; s->angle = 0.0f;
    s->body_idx = -1;
    json_string_after(obj, "name", s->name, sizeof(s->name));
    s->draw_w = json_num_or(obj, "drawW", s->w);
    s->draw_h = json_num_or(obj, "drawH", s->h);
    s->dx = json_num_or(obj, "dx", 0.5f);
    s->dy = json_num_or(obj, "dy", 0.5f);
    s->z = (int)json_num_or(obj, "z", 0.0f);
    lv->spring_count++;
}

static void obj_checkpoint(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Checkpoint *c;
    if (lv->checkpoint_count >= RB4_MAX_CHECKPOINTS) return;
    c = &lv->checkpoints[lv->checkpoint_count];
    memset(c, 0, sizeof(*c));
    if (!json_number_after(obj, "x", &c->x) ||
        !json_number_after(obj, "y", &c->y))
        return;
    c->z = (int)json_num_or(obj, "z", 0.0f);
    lv->checkpoint_count++;
}

static void obj_heart(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Heart *h;
    if (lv->heart_count >= RB4_MAX_HEARTS) return;
    h = &lv->hearts[lv->heart_count];
    memset(h, 0, sizeof(*h));
    if (!json_number_after(obj, "x", &h->x) ||
        !json_number_after(obj, "y", &h->y))
        return;
    lv->heart_count++;
}

static void obj_moving(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Moving *m;
    if (lv->moving_count >= RB4_MAX_MOVING) return;
    m = &lv->moving[lv->moving_count];
    memset(m, 0, sizeof(*m));
    if (!json_number_after(obj, "x", &m->init_x) ||
        !json_number_after(obj, "y", &m->init_y))
        return;
    m->x = m->prev_x = m->init_x;
    m->y = m->prev_y = m->init_y;
    m->w = json_num_or(obj, "w", 150.0f);
    m->h = json_num_or(obj, "h", 28.0f);
    m->dx = json_num_or(obj, "dx", 0.0f);
    m->dy = json_num_or(obj, "dy", 0.0f);
    m->period = json_num_or(obj, "period", 4.0f);
    m->phase = json_num_or(obj, "phase", 0.0f);
    m->kind = (int)json_num_or(obj, "kind", 0.0f);
    lv->moving_count++;
}

static void obj_hazard(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Hazard *h;
    char type[24] = "spikes";
    if (lv->hazard_count >= RB4_MAX_HAZARDS) return;
    h = &lv->hazards[lv->hazard_count];
    memset(h, 0, sizeof(*h));
    json_string_after(obj, "type", type, sizeof(type));
    h->type = hazard_type_from_name(type);
    if (!json_number_after(obj, "x", &h->init_x) ||
        !json_number_after(obj, "y", &h->init_y))
        return;
    h->x = h->init_x;
    h->y = h->init_y;
    h->w = json_num_or(obj, "w", 90.0f);
    h->h = json_num_or(obj, "h", 34.0f);
    h->dx = json_num_or(obj, "dx", 0.0f);
    h->dy = json_num_or(obj, "dy", 0.0f);
    h->period = json_num_or(obj, "period", 2.4f);
    h->phase = json_num_or(obj, "phase", 0.0f);
    h->duty = json_num_or(obj, "duty", 0.55f);
    h->sprite = -1;
    {
        char nm[48] = "";
        if (v71_ctx_game &&
            json_string_after(obj, "asset", nm, sizeof(nm)) && nm[0])
            h->sprite = ensure_sprite(v71_ctx_game, nm,
                (int)json_num_or(obj, "aw", 0.0f),
                (int)json_num_or(obj, "ah", 0.0f));
    }
    h->draw_w = json_num_or(obj, "drawW", h->w);
    h->draw_h = json_num_or(obj, "drawH", h->h);
    h->anchor_dx = json_num_or(obj, "anchorDx", 0.5f);
    h->anchor_dy = json_num_or(obj, "anchorDy", 0.5f);
    h->init_cx = h->cx = json_num_or(obj, "cx", h->x + h->w * 0.5f);
    h->init_cy = h->cy = json_num_or(obj, "cy", h->y + h->h * 0.5f);
    h->min_x = json_num_or(obj, "minX", h->cx);
    h->max_x = json_num_or(obj, "maxX", h->cx);
    h->speed = json_num_or(obj, "speed", 225.0f);
    /* v75: phase do XML e direcao (-1/0/1), nao fracao de ciclo;
     * cx inicial e o x do XML (pode nascer fora da faixa). */
    {
        float pr = json_num_or(obj, "phaseRaw", 0.0f);
        h->init_dir = pr < 0.0f ? -1.0f : pr > 0.0f ? 1.0f :
                      h->cx < h->min_x ? 1.0f :
                      h->cx > h->max_x ? -1.0f : 1.0f;
        h->dir = h->init_dir;
    }
    h->spin = (int)json_num_or(obj, "spin", 0.0f);
    h->z = (int)json_num_or(obj, "z", 0.0f);
    lv->hazard_count++;
}

static void obj_conveyor(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Conveyor *c;
    if (lv->conveyor_count >= RB4_MAX_CONVEYORS) return;
    c = &lv->conveyors[lv->conveyor_count];
    memset(c, 0, sizeof(*c));
    if (!json_number_after(obj, "x1", &c->x1) ||
        !json_number_after(obj, "y1", &c->y1) ||
        !json_number_after(obj, "x2", &c->x2) ||
        !json_number_after(obj, "y2", &c->y2))
        return;
    c->speed = json_num_or(obj, "speed", 130.0f);
    c->z = (int)json_num_or(obj, "z", 0.0f);
    c->button_id = (int)json_num_or(obj, "buttonId", 0.0f);
    c->on_by_default = (int)json_num_or(obj, "onByDefault", 1.0f);
    c->on = c->on_by_default;
    c->vis_x1 = json_num_or(obj, "visX1", c->x1);
    c->vis_x2 = json_num_or(obj, "visX2", c->x2);
    c->draw_h = json_num_or(obj, "drawH", 23.44f);
    c->repeat_x = json_num_or(obj, "repeatX", 960.0f);
    c->wheel_sprite = -1;
    {
        char nm[48] = "";
        if (v71_ctx_game &&
            json_string_after(obj, "wheelAsset", nm, sizeof(nm)) && nm[0])
            c->wheel_sprite = ensure_sprite(v71_ctx_game, nm,
                (int)json_num_or(obj, "wheelAw", 0.0f),
                (int)json_num_or(obj, "wheelAh", 0.0f));
    }
    lv->conveyor_count++;
}

static void obj_gate(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Gate *gt;
    if (lv->gate_count >= RB4_MAX_GATES) return;
    gt = &lv->gates[lv->gate_count];
    memset(gt, 0, sizeof(*gt));
    if (!json_number_after(obj, "x", &gt->x) ||
        !json_number_after(obj, "y", &gt->y))
        return;
    gt->w = json_num_or(obj, "w", 44.0f);
    gt->h = json_num_or(obj, "h", 180.0f);
    gt->id = (int)json_num_or(obj, "id", 1.0f);
    lv->gate_count++;
}

static void obj_switch(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Switch *s;
    if (lv->switch_count >= RB4_MAX_SWITCHES) return;
    s = &lv->switches[lv->switch_count];
    memset(s, 0, sizeof(*s));
    if (!json_number_after(obj, "x", &s->x) ||
        !json_number_after(obj, "y", &s->y))
        return;
    s->id = (int)json_num_or(obj, "id", 1.0f);
    lv->switch_count++;
}

static void obj_special(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Special *sp;
    char type[24] = "boulder";
    if (lv->special_count >= RB4_MAX_SPECIALS) return;
    sp = &lv->specials[lv->special_count];
    memset(sp, 0, sizeof(*sp));
    json_string_after(obj, "type", type, sizeof(type));
    sp->type = special_type_from_name(type);
    if (!json_number_after(obj, "x", &sp->init_x) ||
        !json_number_after(obj, "y", &sp->init_y))
        return;
    sp->x = sp->init_x;
    sp->y = sp->init_y;
    sp->x2 = json_num_or(obj, "x2", sp->x + 400.0f);
    sp->y2 = json_num_or(obj, "y2", sp->y);
    sp->w = json_num_or(obj, "w", 220.0f);
    sp->h = json_num_or(obj, "h", 120.0f);
    sp->r = json_num_or(obj, "r", 55.0f);
    sp->len = json_num_or(obj, "len", 220.0f);
    sp->vx = json_num_or(obj, "vx", 0.0f);
    sp->vy = json_num_or(obj, "vy", 0.0f);
    sp->period = json_num_or(obj, "period", 6.0f);
    sp->phase = json_num_or(obj, "phase", 0.0f);
    sp->id = (int)json_num_or(obj, "id", 1.0f);
    sp->sprite = -1;
    {
        char nm[48] = "";
        if (v71_ctx_game &&
            json_string_after(obj, "asset", nm, sizeof(nm)) && nm[0])
            sp->sprite = ensure_sprite(v71_ctx_game, nm,
                (int)json_num_or(obj, "aw", 0.0f),
                (int)json_num_or(obj, "ah", 0.0f));
    }
    sp->draw_w = json_num_or(obj, "drawW", sp->w);
    sp->draw_h = json_num_or(obj, "drawH", sp->h);
    sp->dx = json_num_or(obj, "dx", 0.5f);
    sp->dy = json_num_or(obj, "dy", 0.5f);
    sp->z = (int)json_num_or(obj, "z", 0.0f);
    sp->density = json_num_or(obj, "density", 1.0f);
    sp->frc = json_num_or(obj, "frc", 0.4f);
    sp->rst = json_num_or(obj, "rst", 0.0f);
    sp->cat = (int)json_num_or(obj, "cat", 1.0f);
    sp->mask = (int)json_num_or(obj, "mask", 65535.0f);
    lv->special_count++;
}

typedef struct {
    Rb4Game *g;
    int layer;
    int parallax;
    int is_bridge;
    float ppu; /* pixels por unidade Unity */
} PlacementCtx;

static void obj_placement(const char *obj, void *ctx_)
{
    PlacementCtx *ctx = (PlacementCtx *)ctx_;
    Rb4Game *g = ctx->g;
    Rb4Placement *pl;
    const char *a;
    char name[48];
    float x, y, w, h, scale = 1.0f, rot = 0.0f;
    int idx, i;

    a = strstr(obj, "\"asset\"");
    if (!a) return;
    a = strchr(a, ':');
    if (!a) return;
    a = strchr(a, '"');
    if (!a) return;
    a++;
    i = 0;
    while (a[i] && a[i] != '"' && i < (int)sizeof(name) - 1) {
        name[i] = a[i]; i++;
    }
    name[i] = '\0';
    if (!json_number_after(obj, "x", &x) || !json_number_after(obj, "y", &y) ||
        !json_number_after(obj, "w", &w) || !json_number_after(obj, "h", &h))
        return;
    json_number_after(obj, "scale", &scale);
    json_number_after(obj, "rotation", &rot);
    idx = rb4_sprite_index(g, name);
    if (idx < 0 || g->level.placement_count >= RB4_MAX_PLACEMENTS) return;
    pl = &g->level.placements[g->level.placement_count++];
    pl->sprite = idx;
    /* Conversao Unity -> mundo px validada na analise (RELATORIO 1.3). */
    pl->cx = 640.0f + x * ctx->ppu;
    pl->cy = 360.0f - y * ctx->ppu;
    pl->w = w * ctx->ppu * scale;
    pl->h = h * ctx->ppu * scale;
    pl->rot_deg = -rot; /* Unity anti-horario -> tela horario */
    pl->layer = ctx->layer;
    pl->parallax = ctx->parallax;
    pl->is_bridge = ctx->is_bridge;
    pl->bridge_x0 = pl->cx - pl->w * 0.5f;
    pl->bridge_x1 = pl->cx + pl->w * 0.5f;
}

/* Sprite sob demanda (arte da fase atual): se nao estiver residente,
 * registra slot acima de base_sprite_count e le o .argb. Ao trocar
 * de fase esses slots sao liberados (so a fase atual fica na RAM). */
/* v121: durante o parse da fase, ensure_sprite so REGISTRA o
 * slot (nome/dimensoes), sem IO. Os pixels sao lidos depois, em
 * load_level, ja fora da janela json->parse onde o console do
 * Lucas parava (log v120: ultima linha fase-json (2/75); o
 * primeiro IO do parse era a caixa da fase 2). Parse vira CPU
 * pura, como na fase 1 (3 ms no mesmo boot). */
static int defer_sprite_io;
static int ensure_sprite(Rb4Game *g, const char *name, int aw, int ah)
{
    int idx = rb4_sprite_index(g, name);
    Rb4Sprite *sp;
    if (idx >= 0) {
        sp = &g->sprites[idx];
        if (!sp->px && !sp->scaled && sp->w >= 0) {
            if (aw > 0) sp->w = aw;
            if (ah > 0) sp->h = ah;
            if (!defer_sprite_io &&
                load_sprite_pixels(g, sp) != 0) {
                /* v124: falha registrada uma vez (w<0 = tentado);
                 * copia parcial nao vira fopen a cada frame. */
                sp->w = -sp->w;
                return -1;
            }
        }
        return sp->w < 0 && !sp->px ? -1 : idx;
    }
    if (g->sprite_count >= RB4_MAX_SPRITES || aw <= 0 || ah <= 0)
        return -1;
    sp = &g->sprites[g->sprite_count];
    memset(sp, 0, sizeof(*sp));
    sp->is_water = strstr(name, "-water") &&
                   !strstr(name, "waterhide"); /* v206 */
    { size_t nn = strlen(name); /* v153 sem snprintf no parse */
      if (nn >= sizeof(sp->name)) nn = sizeof(sp->name) - 1;
      memcpy(sp->name, name, nn); sp->name[nn] = '\0'; }
    sp->w = aw;
    sp->h = ah;
    if (!defer_sprite_io && load_sprite_pixels(g, sp) != 0) {
        sp->w = -sp->w; /* v124: slot tentado, sem retry por frame */
        g->sprite_count++;
        return -1;
    }
    return g->sprite_count++;
}

/* v121: sprites de efeito/expressao residentes desde o boot
 * (antes da v102 eles eram pre-carregados em TODA carga de
 * fase: 31 fopen/malloc/free por transicao, liberados no
 * free_level_art seguinte). Agora entram antes de
 * base_sprite_count e nunca sao liberados na troca de fase:
 * ~1,3 MiB residentes, zero IO/churn na transicao. Se o
 * personagem mudar depois do boot, start_level carrega as
 * expressoes novas sob demanda (comportamento anterior). */
static void preload_resident_sprites(Rb4Game *g)
{
    static const char *const estados[4] = {
        "baixo", "dor", "medo", "surpresa"
    };
    static const int frames[4] = { 6, 5, 6, 4 };
    int ei, fi;
    char nm[48];
    ensure_sprite(g, "rb4-bullet2", 20, 25);
    /* v145: arquivo e 108x72 (31104 B); 72x48 lia so parte
     * com stride errado e embaralhava a imagem. */
    ensure_sprite(g, "rb4-laser-emissor", 108, 72);
    ensure_sprite(g, "rb4-turrel-wheel", 164, 164); /* v123 orbe m3 */
    /* v208 (Lucas): Boombox original (atlas BombBox):
     * quadro do laser vermelho aceso e do olho aberto,
     * residentes p/ a luta do chefe 45 nao ler do pendrive. */
    ensure_sprite(g, "rb4-boombox-laser", 368, 378);
    ensure_sprite(g, "rb4-boombox-olho", 368, 378);
    /* v181 (Lucas): explosao original do inimigo derrotado
     * (quadros 0134-0145 do atlas RollBox, particulas pretas
     * do original), residentes p/ nao ler do pendrive no
     * meio da fase. */
    for (fi = 0; fi < 12; fi++) {
        snprintf(nm, sizeof(nm), "rb4-inimigo-explosao-%d", fi);
        ensure_sprite(g, nm, 155, 129);
    }
    for (fi = 0; fi < 4; fi++) {
        snprintf(nm, sizeof(nm), "rb4-laser-splash-%d", fi);
        ensure_sprite(g, nm, 67, 41);
        snprintf(nm, sizeof(nm), "rb4-splash-%d", fi);
        ensure_sprite(g, nm, 64, 64);
    }
    for (ei = 0; ei < 4; ei++)
        for (fi = 0; fi < frames[ei]; fi++) {
            snprintf(nm, sizeof(nm), "rb4-jogador-%d-%s-%d",
                     g->character, estados[ei], fi);
            ensure_sprite(g, nm, 120, 120);
        }
}


/* v71/v73: corpos/juntas/sensores genericos */
static void obj_body(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Body *b;
    char name[48] = "";
    int i;
    if (lv->body_count >= RB4_MAX_BODIES) return;
    b = &lv->bodies[lv->body_count];
    memset(b, 0, sizeof(*b));
    b->kind = (int)json_num_or(obj, "kind", 0);
    b->init_x = b->x = json_num_or(obj, "x", 0);
    b->init_y = b->y = json_num_or(obj, "y", 0);
    b->init_angle = b->angle = json_num_or(obj, "angle", 0);
    b->w = json_num_or(obj, "w", 40);
    b->h = json_num_or(obj, "h", 40);
    b->dx = json_num_or(obj, "dx", 0.5f);
    b->dy = json_num_or(obj, "dy", 0.5f);
    b->radius = json_num_or(obj, "radius", 0);
    b->dynamic = (int)json_num_or(obj, "dynamic", 2);
    b->sensor = (int)json_num_or(obj, "sensor", 0);
    b->one_side = (int)json_num_or(obj, "oneSide", 0);
    b->z = (int)json_num_or(obj, "z", 0);
    b->density = json_num_or(obj, "density", 1);
    b->id = (int)json_num_or(obj, "id", 0);
    b->flag = (int)json_num_or(obj, "flag", 0);
    b->param1 = json_num_or(obj, "param1", 0);
    b->param2 = json_num_or(obj, "param2", 0);
    b->param3 = json_num_or(obj, "param3", 0);
    b->param4 = json_num_or(obj, "param4", 0);
    b->vert_count = (int)json_num_or(obj, "nv", 0);
    if (b->vert_count > RB4_BODY_MAX_VERTS) b->vert_count = RB4_BODY_MAX_VERTS;
    for (i = 0; i < b->vert_count; i++) {
        char kx[16], ky[16];
        json_vert_key(kx, i, 'x'); /* v153 sem snprintf */
        json_vert_key(ky, i, 'y');
        b->verts[i][0] = json_num_or(obj, kx, 0);
        b->verts[i][1] = json_num_or(obj, ky, 0);
    }
    /* v73 */
    json_string_after(obj, "name", b->name, sizeof(b->name));
    b->cat = (int)json_num_or(obj, "cat", 1.0f);
    b->mask = (int)json_num_or(obj, "mask", 65535.0f);
    b->frc = json_num_or(obj, "frc", 0.4f);
    b->rst = json_num_or(obj, "rst", 0.0f);
    b->a_damp = json_num_or(obj, "aDamp", 0.0f);
    b->l_damp = json_num_or(obj, "lDamp", 0.0f);
    b->friction = b->frc;
    b->np = (int)json_num_or(obj, "np", b->vert_count > 0 ? 1.0f : 0.0f);
    b->no_draw = (int)json_num_or(obj, "noDraw", 0.0f);
    b->button_id = (int)json_num_or(obj, "buttonId", 0.0f);
    {
        char sys[16] = "";
        json_string_after(obj, "system", sys, sizeof(sys));
        b->system = system_from_name(sys);
    }
    b->hold = (int)json_num_or(obj, "hold", (b->flag & 1) ? 1.0f : 0.0f);
    b->orient = json_num_or(obj, "orient", b->param1);
    b->delay = json_num_or(obj, "delay", 0.0f);
    b->axis = (int)json_num_or(obj, "axis", 1.0f);
    b->limit_a_px = json_num_or(obj, "limitApx", b->param1);
    b->limit_b_px = json_num_or(obj, "limitBpx", b->param2);
    b->auto_cycle = (int)json_num_or(obj, "autoCycle", 0.0f);
    b->alt_button_id = (int)json_num_or(obj, "altButtonId", 0.0f);
    b->on_by_default = (int)json_num_or(obj, "onByDefault", 1.0f);
    b->control = (int)json_num_or(obj, "control", 0.0f);
    b->check = (int)json_num_or(obj, "check", 0.0f);
    b->is_exit = (int)json_num_or(obj, "isExit", (b->flag & 2) ? 1.0f : 0.0f);
    b->phase_raw = json_num_or(obj, "phaseRaw", b->param4);
    b->invert = (int)json_num_or(obj, "invert", 0.0f);
    b->sprite = -1;
    if (json_string_after(obj, "asset", name, sizeof(name)) && name[0]) {
        int idx = ensure_sprite(v71_ctx_game, name,
                                (int)json_num_or(obj, "aw", 0),
                                (int)json_num_or(obj, "ah", 0));
        b->sprite = idx;
    }
    lv->body_count++;
}
static void obj_joint(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Joint *jt;
    if (lv->joint_count >= RB4_MAX_JOINTS) return;
    jt = &lv->joints[lv->joint_count];
    memset(jt, 0, sizeof(*jt));
    jt->type = (int)json_num_or(obj, "type", 1);
    jt->a = (int)json_num_or(obj, "a", -1);
    jt->b = (int)json_num_or(obj, "b", -1);
    jt->anchor_ax = json_num_or(obj, "ax", 0); jt->anchor_ay = json_num_or(obj, "ay", 0);
    jt->anchor_bx = json_num_or(obj, "bx", 0); jt->anchor_by = json_num_or(obj, "by", 0);
    jt->axis_x = json_num_or(obj, "axisX", 0);
    jt->axis_y = json_num_or(obj, "axisY", 1);
    jt->limit_a = json_num_or(obj, "limitA", 0);
    jt->limit_b = json_num_or(obj, "limitB", 0);
    jt->has_limits = (int)json_num_or(obj, "hasLimits", 0);
    jt->motor_speed = json_num_or(obj, "motorSpeed", 0);
    jt->motor_force = json_num_or(obj, "motorForce", 0);
    jt->has_motor = (int)json_num_or(obj, "hasMotor", 0);
    jt->max_len = json_num_or(obj, "maxLen", 0);
    jt->rest_x = json_num_or(obj, "restX", 0);
    jt->rest_y = json_num_or(obj, "restY", 0);
    jt->rest_bx = json_num_or(obj, "restBX", jt->rest_x);
    jt->rest_by = json_num_or(obj, "restBY", jt->rest_y);
    jt->ratio = json_num_or(obj, "ratio", 0);
    jt->col = (int)json_num_or(obj, "col", 0.0f);
    jt->max_length_a = json_num_or(obj, "maxLengthA", 0.0f);
    jt->max_length_b = json_num_or(obj, "maxLengthB", 0.0f);
    jt->j1 = (int)json_num_or(obj, "j1", -1.0f);
    jt->j2 = (int)json_num_or(obj, "j2", -1.0f);
    jt->rest_angle = json_num_or(obj, "restAngle", 0.0f);
    json_string_after(obj, "aName", jt->a_name, sizeof(jt->a_name));
    json_string_after(obj, "bName", jt->b_name, sizeof(jt->b_name));
    lv->joint_count++;
}
static void obj_sensor(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4Sensor *sn;
    if (lv->sensor_count >= RB4_MAX_SENSORS) return;
    sn = &lv->sensors[lv->sensor_count];
    memset(sn, 0, sizeof(*sn));
    sn->kind = (int)json_num_or(obj, "kind", 0);
    sn->x = json_num_or(obj, "x", 0); sn->y = json_num_or(obj, "y", 0);
    sn->w = json_num_or(obj, "w", 40); sn->h = json_num_or(obj, "h", 40);
    sn->dir = json_num_or(obj, "dir", 0);
    sn->power = json_num_or(obj, "power", 0);
    sn->period = json_num_or(obj, "period", 0);
    sn->phase = json_num_or(obj, "phase", 0);
    sn->delay = json_num_or(obj, "delay", 0);
    sn->x2 = json_num_or(obj, "x2", sn->x);
    sn->y2 = json_num_or(obj, "y2", sn->y);
    sn->vx = json_num_or(obj, "vx", 0);
    sn->vy = json_num_or(obj, "vy", 0);
    sn->aux = json_num_or(obj, "aux", 0);
    sn->id = (int)json_num_or(obj, "id", 0);
    sn->z = (int)json_num_or(obj, "z", 0.0f);
    sn->rot = json_num_or(obj, "rot", 0.0f);
    sn->button_id = (int)json_num_or(obj, "buttonId", 0.0f);
    sn->on_by_default = (int)json_num_or(obj, "onByDefault", 1.0f);
    sn->on = sn->on_by_default;
    sn->direct = json_num_or(obj, "direct", 0.0f);
    sn->speed_raw = json_num_or(obj, "speedRaw", sn->period);
    sn->burst = (int)json_num_or(obj, "burst", 1.0f);
    sn->to1 = json_num_or(obj, "to1", 0.0f);
    sn->to2 = json_num_or(obj, "to2", 0.0f);
    sn->poly_first = -1;
    lv->sensor_count++;
}

/* Placement direto em px do mundo (fases v10): x/y = centro.
 * "aw"/"ah" = dimensoes do arquivo .argb (arte sob demanda). */
static void obj_placement_direct(const char *obj, void *ctx_)
{
    Rb4Game *g = (Rb4Game *)ctx_;
    Rb4Placement *pl;
    char name[48];
    float x, y, w, h;
    int idx;
    if (!json_string_after(obj, "asset", name, sizeof(name)))
        return;
    if (!json_number_after(obj, "x", &x) || !json_number_after(obj, "y", &y) ||
        !json_number_after(obj, "w", &w) || !json_number_after(obj, "h", &h))
        return;
    if (g->level.placement_count >= RB4_MAX_PLACEMENTS) return;
    idx = ensure_sprite(g, name,
                        (int)json_num_or(obj, "aw", 0.0f),
                        (int)json_num_or(obj, "ah", 0.0f));
    if (idx < 0) return;
    pl = &g->level.placements[g->level.placement_count++];
    memset(pl, 0, sizeof(*pl));
    pl->sprite = idx;
    pl->cx = x;
    pl->cy = y;
    pl->w = w;
    pl->h = h;
    pl->rot_deg = json_num_or(obj, "rotation", 0.0f);
    pl->layer = (int)json_num_or(obj, "layer", 1.0f);
    pl->parallax = (int)json_num_or(obj, "parallax", 0.0f);
    pl->is_bridge = (int)json_num_or(obj, "bridge", 0.0f);
    pl->z = (int)json_num_or(obj, "z", 0.0f);
    pl->bridge_x0 = json_num_or(obj, "bridgeX0", x - w * 0.5f);
    pl->bridge_x1 = json_num_or(obj, "bridgeX1", x + w * 0.5f);
    pl->hide_sensor = (int)json_num_or(obj, "hideSensor", -1.0f);
    pl->repeat_x = json_num_or(obj, "repeatX", 0.0f);
}

/* ---- v73: arrays novos do contrato ---- */
static void obj_viewpoint(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4ViewPoint *v;
    if (lv->view_point_count >= RB4_MAX_VIEWPOINTS) return;
    v = &lv->view_points[lv->view_point_count++];
    v->x = json_num_or(obj, "x", 0.0f);
    v->f = json_num_or(obj, "f", 0.4f);
    v->cam_y = json_num_or(obj, "camY", 360.0f);
    v->h_raw = json_num_or(obj, "hRaw", 0.0f);
}
static void obj_button_link(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4ButtonLink *l;
    char sys[16] = "", tk[16] = "";
    if (lv->button_link_count >= RB4_MAX_BUTTON_LINKS) return;
    l = &lv->button_links[lv->button_link_count++];
    memset(l, 0, sizeof(*l));
    l->button_id = (int)json_num_or(obj, "buttonId", 0.0f);
    l->button_body = (int)json_num_or(obj, "buttonBody", -1.0f);
    json_string_after(obj, "system", sys, sizeof(sys));
    l->system = system_from_name(sys);
    json_string_after(obj, "targetKind", tk, sizeof(tk));
    l->target_kind = button_target_kind_from_name(tk);
    l->target_body = (int)json_num_or(obj, "targetBody", -1.0f);
    l->target_sensor = (int)json_num_or(obj, "targetSensor", -1.0f);
    l->target_conveyor = (int)json_num_or(obj, "targetConveyor", -1.0f);
    l->hold = (int)json_num_or(obj, "hold", 0.0f);
    l->orient = json_num_or(obj, "orient", 0.0f);
    l->delay = json_num_or(obj, "delay", 0.0f);
}
static void parse_verts(const char *obj, int nv, float v[][2])
{
    int i;
    if (nv > RB4_BODY_MAX_VERTS) nv = RB4_BODY_MAX_VERTS;
    for (i = 0; i < nv; i++) {
        char kx[16], ky[16];
        json_vert_key(kx, i, 'x'); /* v153 sem snprintf */
        json_vert_key(ky, i, 'y');
        v[i][0] = json_num_or(obj, kx, 0.0f);
        v[i][1] = json_num_or(obj, ky, 0.0f);
    }
}
static void obj_body_poly(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4BodyPoly *p;
    if (lv->body_poly_count >= RB4_MAX_BODY_POLYS) return;
    p = &lv->body_polys[lv->body_poly_count++];
    memset(p, 0, sizeof(*p));
    p->body = (int)json_num_or(obj, "body", -1.0f);
    p->nv = (int)json_num_or(obj, "nv", 0.0f);
    if (p->nv > RB4_BODY_MAX_VERTS) p->nv = RB4_BODY_MAX_VERTS;
    parse_verts(obj, p->nv, p->v);
}
static void obj_sensor_poly(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4SensorPoly *p;
    if (lv->sensor_poly_count >= RB4_MAX_SENSOR_POLYS) return;
    p = &lv->sensor_polys[lv->sensor_poly_count++];
    memset(p, 0, sizeof(*p));
    p->sensor = (int)json_num_or(obj, "sensor", -1.0f);
    p->nv = (int)json_num_or(obj, "nv", 0.0f);
    if (p->nv > RB4_BODY_MAX_VERTS) p->nv = RB4_BODY_MAX_VERTS;
    parse_verts(obj, p->nv, p->v);
    /* v146: bbox pre-calculada na carga (sensor_inside
     * recalculava a cada consulta, 2x por passo). */
    if (p->nv > 0) {
        int i;
        p->mnx = p->mxx = p->v[0][0];
        p->mny = p->mxy = p->v[0][1];
        for (i = 1; i < p->nv; i++) {
            if (p->v[i][0] < p->mnx) p->mnx = p->v[i][0];
            if (p->v[i][0] > p->mxx) p->mxx = p->v[i][0];
            if (p->v[i][1] < p->mny) p->mny = p->v[i][1];
            if (p->v[i][1] > p->mxy) p->mxy = p->v[i][1];
        }
    }
}
static void obj_mask_poly(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4MaskPoly *p;
    if (lv->mask_poly_count >= RB4_MAX_MASK_POLYS) return;
    p = &lv->mask_polys[lv->mask_poly_count++];
    memset(p, 0, sizeof(*p));
    p->nv = (int)json_num_or(obj, "nv", 0.0f);
    p->z = (int)json_num_or(obj, "z", 10000.0f);
    if (p->nv > RB4_BODY_MAX_VERTS) p->nv = RB4_BODY_MAX_VERTS;
    parse_verts(obj, p->nv, p->v);
}
static void obj_particle(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4ParticlePoint *p;
    char nm[48] = "";
    if (lv->particle_count >= RB4_MAX_PARTICLES) return;
    p = &lv->particles[lv->particle_count++];
    memset(p, 0, sizeof(*p));
    p->x = json_num_or(obj, "x", 0.0f);
    p->y = json_num_or(obj, "y", 0.0f);
    p->z = (int)json_num_or(obj, "z", 0.0f);
    p->draw_w = json_num_or(obj, "drawW", 60.0f);
    p->draw_h = json_num_or(obj, "drawH", 60.0f);
    p->sprite = -1;
    if (v71_ctx_game &&
        json_string_after(obj, "asset", nm, sizeof(nm)) && nm[0])
        p->sprite = ensure_sprite(v71_ctx_game, nm,
            (int)json_num_or(obj, "aw", 0.0f),
            (int)json_num_or(obj, "ah", 0.0f));
}
static void obj_conv_wheel(const char *obj, void *ctx)
{
    Rb4Level *lv = (Rb4Level *)ctx;
    Rb4ConvWheel *w;
    char kind[16] = "";
    if (lv->conv_wheel_count >= RB4_MAX_CONV_WHEELS) return;
    w = &lv->conv_wheels[lv->conv_wheel_count++];
    memset(w, 0, sizeof(*w));
    w->conv = (int)json_num_or(obj, "conv", 0.0f);
    json_string_after(obj, "kind", kind, sizeof(kind));
    w->is_roll = strcmp(kind, "roll") == 0;
    w->x = json_num_or(obj, "x", 0.0f);
    w->y = json_num_or(obj, "y", 0.0f);
    w->z = (int)json_num_or(obj, "z", 0.0f);
}

/* ------------------------------------------------------------------ */
/* Assets                                                              */
/* ------------------------------------------------------------------ */

int rb4_sprite_index(const Rb4Game *g, const char *name)
{
    int i;
    for (i = 0; i < g->sprite_count; i++)
        if (strcmp(g->sprites[i].name, name) == 0) return i;
    return -1;
}

/* Inflate zlib do stb_image (dominio publico, incluido mais abaixo
 * via rb4_cena.inc com STBI_SUPPORT_ZLIB). Decodifica para buffer
 * de tamanho fixo com checagem de limites: retorna os bytes
 * produzidos ou -1 em erro (nunca escreve alem de olen). */
int stbi_zlib_decode_buffer(char *obuffer, int olen,
                            const char *ibuffer, int ilen);

static uint32_t rb4_adler32(const unsigned char *data, long len)
{
    /* Blocos de 5552 bytes: maior bloco sem overflow de 32 bits
     * (mesmo NMAX do zlib), modulo so no fim de cada bloco. */
    uint32_t a = 1, b = 0;
    while (len > 0) {
        long block = len > 5552 ? 5552 : len;
        len -= block;
        while (block-- > 0) {
            a += *data++;
            b += a;
        }
        a %= 65521u;
        b %= 65521u;
    }
    return (b << 16) | a;
}

static uint32_t rb4_be32(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/* v71-leve: le um .argb (cru ou comprimido sem perda) para dst.
 * Formato leve: "RB4Z" + tamanho original u32 BE + Adler32 do
 * original u32 BE + stream zlib do conteudo cru. O nome do arquivo
 * continua .argb; o cabecalho distingue. Fallback: arquivo cru com
 * tamanho == expect e lido como sempre foi (v68/v71 intactas).
 * Memoria: um buffer temporario do tamanho do arquivo em disco
 * (na variante leve, ~1/16 do sprite), liberado antes de voltar.
 * Erro de leitura/descompressao retorna -1 (quem chama trata como
 * asset ausente, igual a antes; nada trava a abertura). */
int rb4_load_argb_file(const char *path, void *dst, long expect)
{
    Rb4File *f;
    long len;
    unsigned char *buf;
    size_t got = 0;
    int ok = -1;

    if (!path || !dst || expect <= 0) return -1;
    f = rb4_fopen(path);
    if (!f) return -1;
    if ((len = rb4_fsize(f)) <= 0) {
        rb4_fclose(f);
        return -1;
    }
    /* Teto de sanidade: cru = expect; leve = cabecalho + stream
     * menor que o cru (so gravamos comprimido se encolher). */
    if (len > expect + 12) {
        rb4_fclose(f);
        return -1;
    }
    /* v155: arquivo cru (variante normal) le DIRETO no
     * destino, sem buffer temporario do tamanho do sprite
     * (ate 20,8 MiB retidos estourariam o heap de 96 MiB
     * junto da arena). So o comprimido da leve usa buffer
     * reutilizavel grow-only (maior arquivo leve: 1,24 MiB).
     * Cabecalho RB4Z so existe se len < expect (comprimido
     * so e gravado se encolher), entao len == expect e cru. */
    if (len == expect) {
        buf = (unsigned char *)dst;
    } else {
        static unsigned char *sbuf;
        static long scap;
        if (len > scap) {
            unsigned char *nb =
                (unsigned char *)realloc(sbuf, (size_t)len);
            if (!nb) {
                rb4_fclose(f);
                return -1;
            }
            sbuf = nb;
            scap = len;
        }
        buf = sbuf;
    }
    while (got < (size_t)len) {
        size_t want = (size_t)len - got;
        size_t n;
        if (want > 262144) want = 262144;
        n = rb4_fread(buf + got, 1, want, f);
        if (n == 0) break;
        got += n;
    }
    rb4_fclose(f);
    if (got == (size_t)len) {
        if (len != expect && len >= 12 &&
            memcmp(buf, "RB4Z", 4) == 0 &&
            (long)rb4_be32(buf + 4) == expect) {
            int produced = stbi_zlib_decode_buffer(
                (char *)dst, (int)expect,
                (const char *)buf + 12, (int)(len - 12));
            if (produced == (int)expect &&
                rb4_adler32((const unsigned char *)dst, expect) ==
                    rb4_be32(buf + 8))
                ok = 0;
        } else if (len == expect) {
            ok = 0; /* ja lido direto no destino */
        }
    }
    return ok;
}

/* Le o .argb de um sprite direto no buffer final. O arquivo e
 * [A,R,G,B] por pixel: no PPC (big-endian) isso ja e o uint32
 * A<<24|R<<16|G<<8|B em memoria, sem conversao; em host
 * little-endian faz byteswap no lugar. Na variante leve o arquivo
 * vem comprimido sem perda e rb4_load_argb_file descomprime para
 * este mesmo buffer (pixels identicos aos do .argb cru). */
static int load_sprite_pixels(Rb4Game *g, Rb4Sprite *sp)
{
    char path[1024];
    long expect, npix, k;
    snprintf(path, sizeof(path), "%s/redball4/assets/%s.argb",
             g->base_dir, sp->name);
    expect = (long)sp->w * (long)sp->h * 4L;
    if (expect <= 0) return -1;
    /* v164: tela cheia recarregada sai de bloco da arena
     * transitoria (sem malloc de 3,6 MiB fragmentavel);
     * sem bloco livre/pinada, segue o caminho de antes. */
    if (load_screen_next)
        sp->px = (uint32_t *)screen_block_alloc((size_t)expect);
    /* v155: fonte de sprite da fase (acima da base) sai da
     * arena reutilizavel; base e residentes (expressoes/
     * splash, que sobrevivem a troca de fase) em malloc. */
    if (sp->px) {
        /* bloco de tela v164 */
    } else if (load_transient_next &&
        g->base_sprite_count > 0 &&
        sp >= &g->sprites[g->base_sprite_count] &&
        sp < &g->sprites[RB4_MAX_SPRITES])
        /* v157: fonte so para construir cache: transitoria. */
        sp->px = (uint32_t *)transient_alloc((size_t)expect);
    else if (g->base_sprite_count > 0 &&
        sp >= &g->sprites[g->base_sprite_count] &&
        sp < &g->sprites[RB4_MAX_SPRITES] &&
        strncmp(sp->name, "rb4-jogador-", 12) != 0 &&
        strncmp(sp->name, "rb4-splash-", 11) != 0)
        sp->px = (uint32_t *)level_alloc((size_t)expect, 0);
    else
        sp->px = (uint32_t *)malloc((size_t)expect);
    if (!sp->px) return -1;
    if (rb4_load_argb_file(path, sp->px, expect) != 0) {
        if (load_screen_next)
            screen_ptr_release(sp->px); /* v164: devolve o bloco */
        else
            level_free(sp->px);
        sp->px = NULL;
        return -1;
    }
    npix = (long)sp->w * (long)sp->h;
    {
        const uint32_t one = 1;
        if (*(const unsigned char *)&one == 1) {
            for (k = 0; k < npix; k++) {
                uint32_t v = sp->px[k];
                sp->px[k] = ((v & 0x000000FFu) << 24) |
                            ((v & 0x0000FF00u) << 8) |
                            ((v & 0x00FF0000u) >> 8) |
                            ((v & 0xFF000000u) >> 24);
            }
        }
    }
    /* v125: opaco + bbox de conteudo numa varredura so, na
     * carga (antes a bbox era varrida no primeiro desenho
     * girado, dentro do render, a cada fase). */
    sp->opaque = 1;
    sp->content_x0 = sp->w; sp->content_y0 = sp->h;
    sp->content_x1 = -1; sp->content_y1 = -1;
    /* v138: loops aninhados, sem div/mod por pixel opaco
     * (tela cheia = ~921 mil pares na carga). Mesma bbox. */
    {
        int xx, yy;
        k = 0;
        for (yy = 0; yy < sp->h; yy++)
            for (xx = 0; xx < sp->w; xx++, k++) {
                unsigned int a = sp->px[k] >> 24;
                if (a != 255) sp->opaque = 0;
                if (a) {
                    if (xx < sp->content_x0) sp->content_x0 = xx;
                    if (xx > sp->content_x1) sp->content_x1 = xx;
                    if (yy < sp->content_y0) sp->content_y0 = yy;
                    if (yy > sp->content_y1) sp->content_y1 = yy;
                }
            }
    }
    if (sp->content_x1 < 0) {
        sp->content_x0 = sp->content_y0 = 0;
        sp->content_x1 = sp->content_y1 = -1;
    }
    sp->content_valid = 1;
    return 0;
}

static int load_assets(Rb4Game *g, const char *base_dir)
{
    char path[1024];
    char *manifest, *p;
    int ok = 0;

    snprintf(path, sizeof(path), "%s/redball4/assets/manifest.json", base_dir);
    manifest = read_entire_file(path, NULL);
    if (!manifest) return -1;
    p = strstr(manifest, "\"sprites\"");
    if (!p) { free(manifest); return -1; }

    /* Cada entrada: "nome": { "width": W, "height": H } */
    while (*p && g->sprite_count < RB4_MAX_SPRITES) {
        char name[48];
        float fw, fh;
        const char *q;
        int i;
        p = strchr(p, '"');
        if (!p) break;
        q = strchr(p + 1, '"');
        if (!q) break;
        i = (int)(q - (p + 1));
        if (i <= 0 || i >= (int)sizeof(name)) { p = (char *)q + 1; continue; }
        memcpy(name, p + 1, (size_t)i);
        name[i] = '\0';
        p = (char *)q + 1;
        if (strcmp(name, "width") == 0 || strcmp(name, "height") == 0 ||
            strcmp(name, "sprites") == 0)
            continue;
        /* O proximo width/height pertencem a este sprite. */
        {
            char obj[256];
            const char *brace = strchr(p, '{');
            const char *end = brace ? strchr(brace, '}') : NULL;
            size_t n;
            if (!brace || !end) break;
            n = (size_t)(end - brace + 1);
            if (n >= sizeof(obj)) continue;
            memcpy(obj, brace, n);
            obj[n] = '\0';
            if (!json_number_after(obj, "width", &fw) ||
                !json_number_after(obj, "height", &fh))
                continue;
            p = (char *)end + 1;
        }
        {
            Rb4Sprite *sp = &g->sprites[g->sprite_count];
            int slang;
            memset(sp, 0, sizeof(*sp));
            sp->is_water = strstr(name, "-water") &&
                           !strstr(name, "waterhide"); /* v206 */
            strcpy(sp->name, name);
            sp->w = (int)fw;
            sp->h = (int)fh;
            slang = screen_language_of(name);
            {
                int sw, sl;
                if (selector_screen_of(name, &sw, &sl)) {
                    /* Seletor: slot registrado, arquivo so sob demanda. */
                    g->sprite_count++;
                    continue;
                }
            }
            if (slang >= 0 && slang != g->language) {
                /* Tela de outro idioma: registra o slot sem ler o
                 * arquivo (recarrega sob demanda ao trocar). */
                g->sprite_count++;
                continue;
            }
            if (load_sprite_pixels(g, sp) != 0) {
                fprintf(stderr, "rb4: asset %s invalido/ausente\n", name);
                /* v134: tela cheia do idioma que faltou (copia
                 * parcial) mantem o slot sem pixels: sem ele o
                 * reload nem sabia da falha e o fallback PT
                 * nunca carregava. */
                if (slang >= 0) g->sprite_count++;
                continue;
            }
            g->sprite_count++;
            ok++;
            if ((ok % 8) == 0)
                progress(g, "assets", ok, 0);
        }
    }
    free(manifest);
    return ok > 0 ? 0 : -1;
}

int rb4_level_implemented(int level)
{
    return level >= 1 && level <= RB4_LEVEL_COUNT;
}

int rb4_level_unlocked(const Rb4Game *g, int level)
{
    if (level < 1 || level > RB4_LEVEL_COUNT) return 0;
#if RB4_TESTE_TUDO_LIBERADO
    (void)g;
    return 1; /* variante de testes: tudo liberado, save intacto */
#else
    return level <= g->unlocked_levels;
#endif
}

/* Libera caches/arte da fase residente (so a atual fica na RAM). */
static void free_level_art(Rb4Game *g)
{
    int i;
    for (i = 0; i < 4; i++) {
        level_free(g->level.background.cache[i]);
        level_free(g->level.background.spans[i]);
        g->level.background.cache[i] = NULL;
        g->level.background.spans[i] = NULL;
        g->level.background.cache_w[i] = 0;
        g->level.background.cache_h[i] = 0;
        g->level.background.span_count[i] = 0;
    }
    for (i = 0; i < g->level.placement_count; i++) {
        if (!g->level.placements[i].cache_shared) {
            level_free(g->level.placements[i].cache);
            level_free(g->level.placements[i].spans);
        }
        g->level.placements[i].cache = NULL;
        g->level.placements[i].spans = NULL;
    }
    if (g->base_sprite_count > 0) {
        /* v125: expressoes do personagem (rb4-jogador-*) ficam
         * residentes entre fases; antes, trocar de personagem
         * fazia 21 fopen/malloc em TODA transicao, no wipe-in. */
        int keep = g->base_sprite_count;
        char pref[24];
        /* v126: so as expressoes do personagem atual ficam;
         * testar os 8 acumulava ~10 MiB residentes. */
        snprintf(pref, sizeof(pref), "rb4-jogador-%d-", g->character);
        for (i = g->base_sprite_count; i < g->sprite_count; i++) {
            if (g->sprites[i].px &&
                strncmp(g->sprites[i].name, pref, strlen(pref)) == 0) {
                if (keep != i) g->sprites[keep] = g->sprites[i];
                keep++;
            } else {
                level_free(g->sprites[i].px);
                level_free(g->sprites[i].scaled);
            }
        }
        for (i = keep; i < g->sprite_count; i++)
            memset(&g->sprites[i], 0, sizeof(g->sprites[i]));
        g->sprite_count = keep;
    }
    /* v155: arte da fase anterior some zerando offsets,
     * sem free em massa no alocador do console. */
    transient_pinned = 0; /* v157 */
    level_arena_reset();
}

static int load_level(Rb4Game *g, const char *base_dir, int level)
{
    char path[1024];
    char *json;
    Rb4Level *lv = &g->level;
    const char *sec;
    float ppu = 138.461538f;
    PlacementCtx ctx;
    int world = (level - 1) / RB4_LEVELS_PER_WORLD + 1;

    snprintf(path, sizeof(path), "%s/levels/redball4/world%d/level%02d.json",
             base_dir, world, level);
    /* v121: ordem da v71/v72 (ultimas que comprovadamente
     * jogavam no console): le o JSON ANTES de liberar a arte
     * anterior. Se a leitura falhar, a fase residente fica
     * intacta. Progresso mantem a ordem fase-liberou/fase-json. */
    /* v155: JSON da fase em buffer reutilizavel grow-only
     * (sem malloc/free na transicao); conteudo identico. */
    {
        static char *jbuf;
        static long jcap;
        Rb4File *jf = rb4_fopen(path);
        long jlen;
        if (!jf) return -1;
        if ((jlen = rb4_fsize(jf)) < 0) {
            rb4_fclose(jf);
            return -1;
        }
        if (jlen + 1 > jcap) {
            char *nb = (char *)realloc(jbuf, (size_t)jlen + 1);
            if (!nb) { rb4_fclose(jf); return -1; }
            jbuf = nb;
            jcap = jlen + 1;
        }
        if (jlen > 0 && rb4_fread(jbuf, 1, (size_t)jlen, jf) !=
                            (size_t)jlen) {
            rb4_fclose(jf);
            return -1;
        }
        rb4_fclose(jf);
        jbuf[jlen] = '\0';
        json = jbuf;
    }
    /* v151: sub-etapas grossas da carga (poucas linhas com
     * flush, sem present): o log da v150 parava em "etapa fase"
     * e nao dizia onde dentro de load_level o console travou. */
    progress(g, "fase-json", level, RB4_LEVEL_COUNT);
    /* v146: copia parcial truncada no meio do JSON (ja
     * aconteceu no pendrive) carregava fase sem buttonLinks/
     * bodyPolys/sensorPolys/frameWalls (vêm depois de
     * placements) e quebrava portas/plataformas sem aviso.
     * Checagem barata no buffer ja lido, antes de liberar a
     * arte residente: arquivo completo termina em '}' e as
     * fases schema 73 tem frameWalls (ultima secao). Falha =
     * mesmo aviso do seletor de sprite faltando (v128). */
    {
        size_t len = strlen(json);
        while (len > 0 && (json[len-1] == ' ' || json[len-1] == '\n' ||
                           json[len-1] == '\r' || json[len-1] == '\t'))
            len--;
        if (len == 0 || json[len-1] != '}' ||
            (level > 1 && !strstr(json, "\"frameWalls\""))) {
            return -1; /* json reutilizavel (v155) */
        }
    }
    free_level_art(g);
    g->loaded_level = 0;
    progress(g, "fase-liberou", level, RB4_LEVEL_COUNT);

    memset(lv, 0, sizeof(*lv));
    lv->id = level;
    lv->world = world;
    /* Fisica padrao (mesma da fase 1) se o JSON nao trouxer. */
    lv->width = 3620.0f;
    lv->player_radius = RB4_PLAYER_RADIUS;
    lv->ground_accel = lv->air_accel = 553.846f;
    lv->max_speed = 553.846f;
    lv->jump_velocity = 553.846f;
    lv->gravity = 1358.308f;
    lv->terminal_velocity = 4153.846f;
    lv->jump_buffer_s = 0.14f;
    lv->coyote_s = 0.12f;
    lv->parallax_factor = 0.952381f;

    lv->height = 720.0f;
    json_number_after(json, "width", &lv->width);
    json_number_after(json, "height", &lv->height);
    if (lv->height < 720.0f) lv->height = 720.0f;
    {
        float v;
        if (json_number_after(json, "proceduralTerrain", &v))
            lv->procedural_terrain = v != 0.0f;
    }
    lv->procedural_terrain_from_x = 0.0f;
    json_number_after(json, "proceduralTerrainFromX",
                      &lv->procedural_terrain_from_x);
    sec = strstr(json, "\"spawn\"");
    if (sec) {
        json_number_after(sec, "x", &lv->spawn_x);
        json_number_after(sec, "y", &lv->spawn_y);
    }
    sec = strstr(json, "\"goal\"");
    if (sec) {
        json_number_after(sec, "x", &lv->goal_x);
        json_number_after(sec, "y", &lv->goal_y);
        json_number_after(sec, "w", &lv->goal_w);
        json_number_after(sec, "h", &lv->goal_h);
    }
    lv->goal_hidden = 0;
    {
        float gh = 0.0f;
        if (json_number_after(json, "goalHidden", &gh))
            lv->goal_hidden = gh != 0.0f;
    }
    sec = strstr(json, "\"physics\"");
    if (sec) {
        json_number_after(sec, "playerRadius", &lv->player_radius);
        lv->player_radius *= RB4_PLAYER_SIZE_FACTOR; /* v149: +6%+7% */
        json_number_after(sec, "groundAcceleration", &lv->ground_accel);
        json_number_after(sec, "airAcceleration", &lv->air_accel);
        json_number_after(sec, "maxHorizontalSpeed", &lv->max_speed);
        json_number_after(sec, "jumpVelocity", &lv->jump_velocity);
        json_number_after(sec, "gravity", &lv->gravity);
        json_number_after(sec, "terminalVelocity", &lv->terminal_velocity);
        json_number_after(sec, "jumpBufferSeconds", &lv->jump_buffer_s);
        json_number_after(sec, "coyoteSeconds", &lv->coyote_s);
    }
    /* v9: velocidade maxima +20% sobre a v8 (fator 0,70 -> 0,84;
     * ver rb4.h). Aceleracoes -10% desde a v8; pulo/gravidade
     * intactos. Vale para todas as fases. */
    lv->ground_accel *= RB4_RUN_ACCEL_FACTOR;
    lv->air_accel *= RB4_RUN_ACCEL_FACTOR;
    lv->max_speed *= RB4_RUN_SPEED_FACTOR;
    json_number_after(json, "pixelsPerUnityUnit", &ppu);
    json_number_after(json, "backgroundParallaxFactor", &lv->parallax_factor);
    if (lv->parallax_factor <= 0.0f) lv->parallax_factor = 0.952381f;

    v71_ctx_game = g; /* v73: sprites de entidades na carga */
    defer_sprite_io = 1; /* v121: parse sem IO */
    json_each_object(json, "terrain", obj_segment, lv);
    json_each_object(json, "coins", obj_coin, lv);
    json_each_object(json, "crates", obj_crate, lv);
    json_each_object(json, "enemies", obj_enemy, lv);
    json_each_object(json, "springs", obj_spring, lv);
    json_each_object(json, "checkpoints", obj_checkpoint, lv);
    json_each_object(json, "hearts", obj_heart, lv);
    json_each_object(json, "movingPlatforms", obj_moving, lv);
    json_each_object(json, "hazards", obj_hazard, lv);
    json_each_object(json, "conveyors", obj_conveyor, lv);
    json_each_object(json, "gates", obj_gate, lv);
    json_each_object(json, "switches", obj_switch, lv);
    json_each_object(json, "specials", obj_special, lv);
    json_each_object(json, "bodies", obj_body, lv);
    json_each_object(json, "joints", obj_joint, lv);
    json_each_object(json, "sensors", obj_sensor, lv);
    lv->goal_kind = (int)json_num_or(json, "goalKind", 0.0f);
    lv->keys_total = (int)json_num_or(json, "keysTotal", 0.0f);
    /* v191 (auditoria mundo 5): keysTotal=1 nas fases 63-74
     * com ate 6 chaves; a saida dourada governa, mas o total
     * guardado passa a ser o numero real de chaves. */
    {
        int ki, kc = 0;
        for (ki = 0; ki < lv->sensor_count; ki++)
            if (lv->sensors[ki].kind == RB4_SENSOR_KEY) kc++;
        if (kc > lv->keys_total) lv->keys_total = kc;
    }

    /* v161 frenteC (auditoria v160, fase 14): jumper dinamico
     * sobre rodas. No XML o jumper e corpo dinamico (type=2,
     * den=1, rot=-0,2028 rad) com revolute p/ wheel1/wheel2;
     * a conversao virou mola estatica e ancorou as rodas no
     * mundo (junta a=-1, aName="jumper"). Video mundo 1:
     * carrinho-catapulta -- subir no braco e descer a ladeira
     * com ele. Restaura o corpo: quad do XML (verts locais
     * em px convertidos, proporcoes medidas do poligono
     * original), angulo das rodas, juntas religadas ao corpo
     * com ancora no centro de cada roda. A mola nao dispara:
     * quem sustenta/lanca e a fisica do carrinho. */
    {
        int si, ji;
        for (si = 0; si < lv->spring_count; si++) {
            Rb4Spring *sp = &lv->springs[si];
            Rb4Body *b;
            int ligadas = 0;
            float ang = 0.0f;
            if (!sp->name[0]) continue;
            for (ji = 0; ji < lv->joint_count; ji++) {
                Rb4Joint *jt = &lv->joints[ji];
                if (jt->type == RB4_JOINT_REVOLUTE && jt->a < 0 &&
                    jt->b >= 0 && jt->b < lv->body_count &&
                    strcmp(jt->a_name, sp->name) == 0)
                    ligadas++;
            }
            if (!ligadas || lv->body_count >= RB4_MAX_BODIES)
                continue;
            for (ji = 0; ji < lv->joint_count; ji++) {
                Rb4Joint *jt = &lv->joints[ji];
                if (jt->a < 0 && jt->b >= 0 &&
                    jt->b < lv->body_count &&
                    strcmp(jt->a_name, sp->name) == 0) {
                    ang = lv->bodies[jt->b].init_angle;
                    break;
                }
            }
            /* Rodas guardam o rot do XML em radianos (-0,2);
             * o motor usa graus. */
            if (ang > -1.0f && ang < 1.0f)
                ang *= 57.2958f;
            b = &lv->bodies[lv->body_count];
            memset(b, 0, sizeof(*b));
            b->kind = 0;
            b->init_x = b->x = sp->init_x;
            b->init_y = b->y = sp->init_y;
            b->init_angle = b->angle = ang;
            b->w = sp->w; b->h = sp->h;
            b->dx = sp->dx; b->dy = sp->dy;
            b->dynamic = 2;
            b->z = sp->z;
            b->density = 1.0f;   /* den do XML */
            b->frc = 0.4f;       /* frc do XML */
            b->friction = b->frc;
            b->cat = 1; b->mask = 65535;
            b->np = 1; b->no_draw = 1; b->sprite = -1;
            b->on_by_default = 1;
            strncpy(b->name, sp->name, sizeof(b->name) - 1);
            /* Quad original (XML x1,5): (-173,106) (-185,87)
             * (-17,-13) (-5,7), escalado por w/h da mola. */
            b->vert_count = 4;
            b->verts[0][0] = -0.968f * sp->w;
            b->verts[0][1] =  0.890f * sp->h;
            b->verts[1][0] = -1.032f * sp->w;
            b->verts[1][1] =  0.728f * sp->h;
            b->verts[2][0] = -0.095f * sp->w;
            b->verts[2][1] = -0.105f * sp->h;
            b->verts[3][0] = -0.030f * sp->w;
            b->verts[3][1] =  0.057f * sp->h;
            sp->body_idx = lv->body_count;
            sp->angle = ang;
            lv->body_count++;
            for (ji = 0; ji < lv->joint_count; ji++) {
                Rb4Joint *jt = &lv->joints[ji];
                float dx, dy, ca, sa, rad;
                if (jt->type != RB4_JOINT_REVOLUTE || jt->a >= 0 ||
                    jt->b < 0 || jt->b >= lv->body_count ||
                    strcmp(jt->a_name, sp->name) != 0)
                    continue;
                dx = jt->rest_x - sp->init_x;
                dy = jt->rest_y - sp->init_y;
                rad = ang * (float)M_PI / 180.0f;
                ca = cosf(rad); sa = sinf(rad);
                jt->a = sp->body_idx;
                jt->anchor_ax = dx * ca + dy * sa;
                jt->anchor_ay = -dx * sa + dy * ca;
                jt->anchor_bx = 0.0f;
                jt->anchor_by = 0.0f;
            }
        }
    }

    /* Chefe (objeto unico ou null). */
    sec = strstr(json, "\"boss\"");
    if (sec) {
        const char *brace = strchr(sec, '{');
        const char *colon = strchr(sec, ':');
        if (brace && colon && brace < colon + 8) {
            static char obj[2048]; /* v121 fora da stack */
            const char *endb = strchr(brace, '}');
            if (endb && (size_t)(endb - brace + 1) < sizeof(obj)) {
                Rb4Boss *b = &lv->boss;
                memcpy(obj, brace, (size_t)(endb - brace + 1));
                obj[endb - brace + 1] = '\0';
                memset(b, 0, sizeof(*b));
                b->present = 1;
                b->type = (int)json_num_or(obj, "type", (float)world);
                b->init_x = json_num_or(obj, "x", lv->width - 500.0f);
                b->init_y = json_num_or(obj, "y", 470.0f);
                b->x = b->init_x;
                b->y = b->init_y;
                b->min_x = json_num_or(obj, "minX", b->x - 420.0f);
                b->max_x = json_num_or(obj, "maxX", b->x + 320.0f);
                b->w = json_num_or(obj, "w", 150.0f);
                b->h = json_num_or(obj, "h", 150.0f);
                b->draw_w = json_num_or(obj, "drawW", b->w);
                b->draw_h = json_num_or(obj, "drawH", b->h);
                b->draw_dy = json_num_or(obj, "drawDy", 0.0f);
                b->hp = b->max_hp = (int)json_num_or(obj, "hp", 6.0f);
                b->speed = json_num_or(obj, "speed", 85.0f);
                b->dir = -1.0f;
                b->canvas_w = json_num_or(obj, "canvasW", b->draw_w);
                b->canvas_h = json_num_or(obj, "canvasH", b->draw_h);
                b->draw_dx = json_num_or(obj, "drawDx", 0.0f);
                b->dx = json_num_or(obj, "dx", 0.5f);
                b->dy = json_num_or(obj, "dy", 0.5f);
                b->z = (int)json_num_or(obj, "z", 0.0f);
                b->cat = (int)json_num_or(obj, "cat", 1.0f);
                b->mask = (int)json_num_or(obj, "mask", 65535.0f);
                b->ground_y = b->init_y;
                b->sprite = b->angry_sprite = -1;
                {
                    static const int tired_wh[5][2] = {
                        {0, 0}, {114, 114}, {189, 151},
                        {203, 203}, {160, 160}};
                    int ti;
                    for (ti = 0; ti < 10; ti++) {
                        b->tired_sprite[ti] = -1;
                        if (world >= 1 && world <= 4) {
                            char tn[40] = "rb4-chefe0-cansado-0";
                            tn[9] = (char)('0' + world); /* v153 */
                            tn[19] = (char)('0' + ti);
                            b->tired_sprite[ti] = ensure_sprite(
                                g, tn, tired_wh[world][0],
                                tired_wh[world][1]);
                        }
                    }
                }
                {
                    int ai;
                    for (ai = 0; ai < 28; ai++) {
                        char an[40];
                        b->anim_sprite[ai] = -1;
                        if (world == 1) {
                            /* v230 (Lucas): dentes do chefe 1
                             * se mexendo -- quadros originais
                             * base/angry/static (6 cada) do
                             * Boss_1.plist; antes so o quadro
                             * 0001 de cada um era usado e a
                             * boca ficava congelada. */
                            if (ai >= 18) continue;
                            snprintf(an, sizeof(an),
                                     "rb4-chefe1-%s-%d",
                                     ai < 6 ? "base" :
                                     ai < 12 ? "angry" : "static",
                                     ai % 6);
                            b->anim_sprite[ai] = ensure_sprite(
                                g, an, 114, 114);
                            continue;
                        }
                        if (world != 3) continue;
                        if (ai < 6)
                            snprintf(an, sizeof(an),
                                     "rb4-chefe3-base-%d", ai);
                        else if (ai < 18)
                            snprintf(an, sizeof(an),
                                     "rb4-chefe3-bravo-%d", ai - 6);
                        else
                            snprintf(an, sizeof(an),
                                     "rb4-chefe3-parado-%d", ai - 18);
                        b->anim_sprite[ai] = ensure_sprite(
                            g, an, 203, 203);
                    }
                }
                {
                    char nm[48] = "";
                    if (json_string_after(obj, "asset", nm, sizeof(nm)) &&
                        nm[0])
                        b->sprite = ensure_sprite(g, nm,
                            (int)json_num_or(obj, "aw", 0.0f),
                            (int)json_num_or(obj, "ah", 0.0f));
                    nm[0] = '\0';
                    if (json_string_after(obj, "angryAsset", nm,
                                          sizeof(nm)) && nm[0])
                        b->angry_sprite = ensure_sprite(g, nm,
                            (int)json_num_or(obj, "angryAw", 0.0f),
                            (int)json_num_or(obj, "angryAh", 0.0f));
                }
            }
        }
    }

    /* v121: sem pre-carga v102 aqui (31 fopen por transicao);
     * efeitos/expressoes sao residentes desde o boot. */
    ctx.g = g; ctx.ppu = ppu; ctx.is_bridge = 0;
    ctx.layer = 0; ctx.parallax = 1;
    json_each_object(json, "backgrounds", obj_placement, &ctx);
    ctx.layer = 1; ctx.parallax = 0;
    json_each_object(json, "terrainSprites", obj_placement, &ctx);
    ctx.layer = 2; ctx.is_bridge = 0;
    json_each_object(json, "stairSprites", obj_placement, &ctx);
    ctx.is_bridge = 1;
    json_each_object(json, "bridgeSprites", obj_placement, &ctx);
    /* Placements diretos em px (fases v10). */
    json_each_object(json, "placements", obj_placement_direct, g);

    /* ---- v73: contrato novo (ausente na fase 1 = esquema 0) ---- */
    lv->schema_version = (int)json_num_or(json, "schemaVersion", 0.0f);
    lv->player_z = (int)json_num_or(json, "playerZ", 0.0f);
    lv->player_cat = (int)json_num_or(json, "playerCat", 100.0f);
    lv->player_mask = (int)json_num_or(json, "playerMask", 65533.0f);
    {
        const char *goal = strstr(json, "\"goal\"");
        if (goal) {
            lv->goal_z = (int)json_num_or(goal, "z", 0.0f);
            if (lv->schema_version >= 73)
                lv->goal_kind = (int)json_num_or(goal, "kind",
                                                 (float)lv->goal_kind);
        }
    }
    json_each_object(json, "viewPoints", obj_viewpoint, lv);
    {   /* v104: ordena por x (fase 47 vinha fora de ordem e a
         * camera interpolava no segmento errado no fim). */
        int a2, b2;
        for (a2 = 0; a2 < lv->view_point_count; a2++)
            if (lv->view_points[a2].x > lv->width)
                lv->view_points[a2].x = lv->width; /* v107 fase 47 */
        for (a2 = 1; a2 < lv->view_point_count; a2++) {
            Rb4ViewPoint tmp = lv->view_points[a2];
            for (b2 = a2 - 1; b2 >= 0 &&
                 lv->view_points[b2].x > tmp.x; b2--)
                lv->view_points[b2 + 1] = lv->view_points[b2];
            lv->view_points[b2 + 1] = tmp;
        }
    }
    json_each_object(json, "buttonLinks", obj_button_link, lv);
    json_each_object(json, "bodyPolys", obj_body_poly, lv);
    json_each_object(json, "sensorPolys", obj_sensor_poly, lv);
    json_each_object(json, "maskPolys", obj_mask_poly, lv);
    json_each_object(json, "particles", obj_particle, lv);
    json_each_object(json, "convWheels", obj_conv_wheel, lv);
    /* background: objeto singular (nao "backgrounds" do Unity) */
    {
        const char *bg = strstr(json, "\"background\"");
        if (bg) {
            const char *open = strchr(bg, '{');
            if (open) {
                static char obj[2048]; /* v121 */
                int depth = 0, oi = 0;
                const char *q;
                for (q = open; *q && oi < (int)sizeof(obj) - 1; q++) {
                    if (*q == '{') depth++;
                    if (*q == '}') depth--;
                    obj[oi++] = *q;
                    if (depth == 0) break;
                }
                obj[oi] = '\0';
                {
                    Rb4Background *B = &lv->background;
                    char mode[16] = "", anch[16] = "", nm[48] = "";
                    float r, gg, bb;
                    B->present = 1;
                    B->world = (int)json_num_or(obj, "world", 0.0f);
                    json_string_after(obj, "mode", mode, sizeof(mode));
                    B->tile_mode = strcmp(mode, "screenTile") == 0;
                    r = json_num_or(obj, "fillR", 0.0f);
                    gg = json_num_or(obj, "fillG", 0.0f);
                    bb = json_num_or(obj, "fillB", 0.0f);
                    /* fillR/G/B vem em 0..255 no JSON v73 */
                    if (r <= 1.0f && gg <= 1.0f && bb <= 1.0f) {
                        r *= 255.0f; gg *= 255.0f; bb *= 255.0f;
                    }
                    B->fill = ((uint32_t)(r + 0.5f) << 16) |
                              ((uint32_t)(gg + 0.5f) << 8) |
                              (uint32_t)(bb + 0.5f);
                    B->back1_sprite = B->back2_sprite = -1;
                    if (json_string_after(obj, "back1Asset", nm,
                                          sizeof(nm)) && nm[0])
                        B->back1_sprite = ensure_sprite(g, nm,
                            (int)json_num_or(obj, "back1Aw", 0.0f),
                            (int)json_num_or(obj, "back1Ah", 0.0f));
                    nm[0] = '\0';
                    if (json_string_after(obj, "back2Asset", nm,
                                          sizeof(nm)) && nm[0])
                        B->back2_sprite = ensure_sprite(g, nm,
                            (int)json_num_or(obj, "back2Aw", 0.0f),
                            (int)json_num_or(obj, "back2Ah", 0.0f));
                    B->back1_w = json_num_or(obj, "back1W", 960.0f);
                    B->back1_h = json_num_or(obj, "back1H", 480.0f);
                    B->back2_w = json_num_or(obj, "back2W", 960.0f);
                    B->back2_h = json_num_or(obj, "back2H", 0.0f);
                    B->back1_parallax =
                        json_num_or(obj, "back1Parallax", 0.25f);
                    B->back2_parallax =
                        json_num_or(obj, "back2Parallax", 0.45f);
                    json_string_after(obj, "back1Anchor", anch,
                                      sizeof(anch));
                    B->back1_anchor =
                        background_back1_anchor_from_name(anch);
                    anch[0] = '\0';
                    json_string_after(obj, "back2Anchor", anch,
                                      sizeof(anch));
                    B->back2_anchor =
                        background_back2_anchor_from_name(anch);
                    B->tile_w = json_num_or(obj, "tileW", B->back1_w);
                    B->tile_h = json_num_or(obj, "tileH", B->back1_h);
                }
            }
        }
    }
    /* Liga poligonos aos sensores e prepara juntas especiais. */
    {
        int i, j;
        for (i = 0; i < lv->sensor_poly_count; i++) {
            int si = lv->sensor_polys[i].sensor;
            if (si >= 0 && si < lv->sensor_count) {
                Rb4Sensor *sn = &lv->sensors[si];
                if (sn->poly_first < 0) sn->poly_first = i;
                sn->poly_count++;
            }
        }
        for (i = 0; i < lv->joint_count; i++) {
            Rb4Joint *jt = &lv->joints[i];
            Rb4Body *ba = jt->a >= 0 && jt->a < lv->body_count
                              ? &lv->bodies[jt->a] : NULL;
            Rb4Body *bb = jt->b >= 0 && jt->b < lv->body_count
                              ? &lv->bodies[jt->b] : NULL;
            jt->init_angle_a = ba ? ba->init_angle : 0.0f;
            jt->init_angle_b = bb ? bb->init_angle : 0.0f;
            if (jt->type == RB4_JOINT_PULLEY && ba && bb) {
                /* Sem ancoras no XML: teto acima de cada prancha
                 * (incerteza documentada no relatorio). */
                float top = (ba->init_y < bb->init_y ? ba->init_y
                                                     : bb->init_y) - 240.0f;
                jt->pulley_ax = ba->init_x; jt->pulley_ay = top;
                jt->pulley_bx = bb->init_x; jt->pulley_by = top;
                {
                    float dax = ba->init_x - jt->pulley_ax;
                    float day = ba->init_y - jt->pulley_ay;
                    float dbx = bb->init_x - jt->pulley_bx;
                    float dby = bb->init_y - jt->pulley_by;
                    float ratio = jt->ratio != 0.0f ? jt->ratio : 1.0f;
                    jt->pulley_const = sqrtf(dax*dax + day*day) +
                        ratio * sqrtf(dbx*dbx + dby*dby);
                }
            }
            (void)j;
        }
    }

    if (level == 1) {
        /* Segmentos da ponte de troncos da fase 1 (diagonais
         * x~2477-2754): sao os que balancam com o peso do jogador. */
        int i;
        for (i = 0; i < lv->segment_count; i++) {
            Rb4Segment *sg = &lv->segments[i];
            float lo = sg->x1 < sg->x2 ? sg->x1 : sg->x2;
            float hi = sg->x1 < sg->x2 ? sg->x2 : sg->x1;
            if (lo >= 2470.0f && hi <= 2760.0f &&
                sg->y1 > 390.0f && sg->y1 < 500.0f &&
                sg->y2 > 390.0f && sg->y2 < 500.0f &&
                hi - lo > 30.0f)
                sg->is_bridge = 1;
        }
    }

    if (level == 1) {
        lv->bridge_x0 = 2477.0f;
        lv->bridge_x1 = 2754.0f;
    }
    {
        int i;
        if (level != 1) {
            lv->bridge_x0 = 0.0f;
            lv->bridge_x1 = 0.0f;
        }
        for (i = 0; i < lv->segment_count; i++) {
            Rb4Segment *sg = &lv->segments[i];
            float lo, hi;
            if (!sg->is_bridge) continue;
            lo = sg->x1 < sg->x2 ? sg->x1 : sg->x2;
            hi = sg->x1 < sg->x2 ? sg->x2 : sg->x1;
            if (level == 1) continue;
            if (lv->bridge_x1 <= lv->bridge_x0 || lo < lv->bridge_x0)
                lv->bridge_x0 = lo;
            if (hi > lv->bridge_x1) lv->bridge_x1 = hi;
        }
    }
    /* v121: pixels dos sprites registrados sem IO (parse,
     * chefe, placements, fundo, particulas), lidos aqui em
     * sequencia, fora da janela json->parse do crash. Falha =
     * sprite sem px; desenho/cache pulam, como asset ausente.
     * v151: fonte de placement grande/fundo NAO entra aqui
     * (sprite_source_deferred): ela e lida na hora do cache
     * dela e liberada em seguida, sem reter as 8 fontes da
     * fase ao mesmo tempo. Quem fica residente (entidade,
     * minusculo, sem placement/fundo) le como antes. */
    defer_sprite_io = 0;
    /* v152: o log da v151 parou entre fase-liberou e
     * fase-sprites, janela que contem o parse inteiro e a
     * leitura dos sprites residentes (fase 2: 4 pequenos, o
     * primeiro e a caixa box1). fase-parse separa parse (CPU
     * pura, sem IO/malloc) da leitura; fase-sprite1 marca que
     * o primeiro fopen/malloc/inflate dessa janela completou.
     * Duas linhas com flush, sem present/audio_fill. */
    progress(g, "fase-parse", level, RB4_LEVEL_COUNT);
    {
        int i, faltou_placement = 0, leu_primeiro = 0;
        for (i = g->base_sprite_count; i < g->sprite_count; i++) {
            Rb4Sprite *sp = &g->sprites[i];
            if (!sp->px && !sp->scaled && sp->w > 0 && sp->h > 0 &&
                !sprite_source_deferred(g, i)) {
                load_sprite_pixels(g, sp);
                if (!leu_primeiro) {
                    leu_primeiro = 1;
                    progress(g, "fase-sprite1", level,
                             RB4_LEVEL_COUNT);
                }
            }
        }
        /* v128: sprite de placement sem pixels = copia parcial
         * no pendrive (ja aconteceu com o Lucas): recusa a
         * fase e cai no aviso do seletor, em vez de terreno
         * invisivel com colisao. Sprite decorativo/efeito
         * ausente continua so pulando o desenho. v151: fonte
         * adiada ainda nao foi lida de proposito; a falta dela
         * e detectada em build_caches, com a mesma recusa. */
        for (i = 0; i < lv->placement_count; i++) {
            int si = lv->placements[i].sprite;
            if (si >= 0 && si < g->sprite_count &&
                !sprite_source_deferred(g, si) &&
                !g->sprites[si].px && !g->sprites[si].scaled)
                faltou_placement = 1;
        }
        if (faltou_placement) { return -1; }
    }
    if (lv->segment_count <= 0) return -1;
    progress(g, "fase-sprites", level, RB4_LEVEL_COUNT);
    lv->enemy_count_orig = lv->enemy_count;
    g->loaded_level = level;
    {
        int i;
        g->stars_total = 0;
        for (i = 0; i < lv->coin_count; i++)
            g->stars_total += lv->coins[i].value;
    }
    return 0;
}

/* v169: sprites de morte (serra 4 + laser 3 + agua + abismo,
 * 477.612 B crus) pre-carregados NA CARGA da fase: antes a 1a
 * morte de cada tipo em cada fase fazia fopen+inflate no
 * gameplay e bump na arena (chunk novo de 4 MiB no meio do
 * jogo se a cauda nao coubesse). Custo no pico da fase: fase
 * 66 ~35.641 -> ~36.107 KiB, margem da arena 1.223 -> ~757
 * KiB (frente perf); sem IO/alocacao no quadro da morte.
 * Falha de leitura nao derruba a fase (slot tentado, sem
 * retry por quadro). Chamado tambem no boot (fase 1 entra
 * por load_level direto, sem rb4_load_level). */
static void preload_death_sprites(Rb4Game *g)
{
    int fi;
    char nm[32];
    for (fi = 0; fi < 4; fi++) {
        snprintf(nm, sizeof(nm), "rb4-morte-serra-%d", fi);
        ensure_sprite(g, nm, 141, 124);
    }
    for (fi = 0; fi < 3; fi++) {
        snprintf(nm, sizeof(nm), "rb4-morte-laser-%d", fi);
        ensure_sprite(g, nm, 83, 83);
    }
    /* v196 (Lucas): afogado muda a cor por personagem;
     * imagens dele em baixa resolucao p/ os outros 7
     * (rb4-morte-agua-1..7), sem redesenhar. */
    for (fi = 0; fi < 8; fi++) {
        snprintf(nm, sizeof(nm), "rb4-morte-agua-%d", fi);
        ensure_sprite(g, nm, 120, 120);
    }
    ensure_sprite(g, "rb4-morte-abismo-0", 120, 120);
}

int rb4_load_level(Rb4Game *g, int level)
{
    /* v123 (ordem do Lucas: ajustes sobre a v70, v60 como
     * referencia segura de carga): caminho simples da v60/v70,
     * sem release_placement_sources (churn extra de free que a
     * v60/v70 nao tinha). Caches de placement/fundo ficam: sem
     * eles o render volta ao blit escalado por quadro que
     * derrubava o fps.
     * v151 (hang da v150 na carga da fase 2, log parando apos
     * "etapa fase"): sub-etapas grossas com flush (fase-json/
     * fase-liberou/fase-sprites em load_level, fase-caches/
     * fase-fundo aqui; sem present, sem log por sprite), tela
     * do seletor liberada antes da carga (recarrega ao voltar)
     * e fonte grande de placement/fundo lida so na hora do
     * cache dela e liberada em seguida. Audio/save intactos. */
    if (!rb4_level_implemented(level)) return -1;
    release_selector_screen(g);
    release_menu_screens(g); /* v158: 10.800 KiB fora do gameplay */
    if (g->loaded_level == level) { g->current_level = level; return 0; }
    progress(g, "fase", level, RB4_LEVEL_COUNT);
    if (load_level(g, g->base_dir, level) != 0) {
        progress(g, "fase-faltou", level, RB4_LEVEL_COUNT);
        return -1;
    }
    progress(g, "fase-caches", level, RB4_LEVEL_COUNT);
    if (build_caches(g) != 0) {
        /* v151/v128: fonte de placement adiada faltou (copia
         * parcial): mesma recusa de antes, aviso no seletor. */
        g->loaded_level = 0;
        progress(g, "fase-faltou", level, RB4_LEVEL_COUNT);
        return -1;
    }
    progress(g, "fase-fundo", level, RB4_LEVEL_COUNT);
    build_bg_caches(g);
    /* v169: sprites de morte pre-carregados na carga (ver
     * preload_death_sprites). */
    preload_death_sprites(g);
    g->caches_next = g->level.placement_count;
    /* v190 (Lucas viu na prova do titulo): a fase carregada
     * e a fase atual antes do reset, senao a camera usa o
     * zoom da fase anterior (fase 1: recorte deslocado) e
     * falta um pedaco do terreno na esquerda ao renderizar
     * logo apos a carga. No fluxo real o start_level ja
     * recalculava, mas a carga sozinha tem que deixar a
     * camera certa. */
    g->current_level = level;
    rb4_reset_level(g);
    progress(g, "fase-pronta", level, RB4_LEVEL_COUNT);
    return 0;
}

int rb4_init(Rb4Game *g, const char *base_dir)
{
    return rb4_init_ex(g, base_dir, NULL, NULL, 0);
}

int rb4_init_ex(Rb4Game *g, const char *base_dir,
                Rb4ProgressCb cb, void *ctx, int defer_caches)
{
    memset(g, 0, sizeof(*g));
    g->progress_cb = cb;
    g->progress_ctx = ctx;
    snprintf(g->base_dir, sizeof(g->base_dir), "%s", base_dir);
    g->level.width = 3620.0f;
    g->level.player_radius = RB4_PLAYER_RADIUS;
    g->level.ground_accel = g->level.air_accel =
        553.846f * RB4_RUN_ACCEL_FACTOR;
    g->level.max_speed = 553.846f * RB4_RUN_SPEED_FACTOR;
    g->level.jump_velocity = 553.846f;
    g->level.gravity = 1358.308f;
    g->level.terminal_velocity = 4153.846f;
    g->level.jump_buffer_s = 0.14f;
    g->level.coyote_s = 0.12f;
    g->level.parallax_factor = 0.952381f;
    g->state = RB4_STATE_MENU;
    g->menu_sel = 1; /* Inicio */
    /* Padroes das abas; o save (se existir) sobrescreve. A bola
     * principal/padrao e a Vermelha (RB4_DEFAULT_CHARACTER, v14);
     * ate a v13 era o tomate (indice 2), a selecionada na foto de
     * referencia da aba Personagens. */
    g->character = RB4_DEFAULT_CHARACTER;
    g->char_cursor = RB4_DEFAULT_CHARACTER;
    g->config_cursor = 0;
    g->music_on = 1;
    g->sound_on = 1;
    g->controls_alt = 0;
    g->language = RB4_LANG_PT;
    g->lives = RB4_MAX_LIVES;
    g->current_level = 1;
    g->unlocked_levels = 1;
    g->selector_world = 0;
    g->selector_cursor = 0;
    g->selector_world_loaded = -1;
    g->selector_lang_loaded = -1;
    /* Save antes dos assets: o idioma salvo decide quais telas
     * cheias carregar. Ausente/invalido mantem os padroes. */
    progress(g, "save", 0, 1);
    {
        char path[1024];
        snprintf(path, sizeof(path), "%s/redball4-save.txt", base_dir);
        rb4_save_load(g, path);
        g->char_cursor = g->character;
        /* v101: seletor abre na fase desbloqueada do save. */
        {
            int lv = g->unlocked_levels;
            if (lv < 1) lv = 1;
            if (lv > RB4_LEVEL_COUNT) lv = RB4_LEVEL_COUNT;
            g->selector_world = (lv - 1) / RB4_LEVELS_PER_WORLD;
            g->selector_cursor = (lv - 1) % RB4_LEVELS_PER_WORLD;
        }
        g->save_dirty = 0;
    }
    /* v134: com idioma salvo ES/EN, a 1a renderizacao passa
     * por reload_screens: se a tela dele faltar no disco, o
     * fallback PT carrega em vez de menu sem rotulos. */
    g->screens_language = g->language == RB4_LANG_PT
                          ? g->language : -1;
    progress(g, "framebuffer", 0, 1);
    g->fb = (uint32_t *)malloc((size_t)RB4_FB_W * RB4_FB_H *
                               sizeof(uint32_t));
    if (!g->fb) return -1;
    arena_prealloc(g); /* v158: blocos gigantes antes dos assets */
    progress(g, "assets", 0, 0);
    if (load_assets(g, base_dir) != 0) return -1;
    progress(g, "assets-prontos", g->sprite_count, g->sprite_count);
    preload_resident_sprites(g); /* v121: residentes, sem churn */
    g->base_sprite_count = g->sprite_count;
    progress(g, "level", 0, 1);
    if (load_level(g, base_dir, 1) != 0) return -1;
    {
        int i;
        g->stars_total = 0;
        for (i = 0; i < g->level.coin_count; i++)
            g->stars_total += g->level.coins[i].value;
    }
    progress(g, "telas", 0, 1);
    build_screen_caches(g);
    build_bg_caches(g);
    if (defer_caches) {
        g->caches_next = 0;
        progress(g, "caches-adiados", 0, g->level.placement_count);
    } else {
        progress(g, "caches", 0, g->level.placement_count);
        if (build_caches(g) != 0) return -1; /* v151/v128 */
        build_bg_caches(g);
        release_placement_sources(g);
        g->caches_next = g->level.placement_count;
    }
    preload_death_sprites(g); /* v169: fase 1 do boot idem */
    rb4_reset_level(g);
    g->state = RB4_STATE_MENU;
    abertura_carregar(g); /* v169: so no boot, falha = menu */
    progress(g, "motor-pronto", 1, 1);
    return 0;
}

int rb4_build_next_cache(Rb4Game *g)
{
    if (g->caches_next >= g->level.placement_count)
        return 0;
    {
        Rb4Placement *pl = &g->level.placements[g->caches_next];
        int j;
        pl->cache_shared = 0;
        if (!(pl->w < 24.0f && pl->h < 24.0f)) {
            for (j = 0; j < g->caches_next; j++) {
                Rb4Placement *o = &g->level.placements[j];
                if (o->cache && o->sprite == pl->sprite &&
                    fabsf(o->w - pl->w) < 1.0f &&
                    fabsf(o->h - pl->h) < 1.0f &&
                    fabsf(o->rot_deg - pl->rot_deg) < 0.5f &&
                    fabsf(o->repeat_x - pl->repeat_x) < 1.0f) {
                    pl->cache = o->cache; pl->spans = o->spans;
                    pl->cache_w = o->cache_w; pl->cache_h = o->cache_h;
                    pl->cache_ox = o->cache_ox; pl->cache_oy = o->cache_oy;
                    pl->span_count = o->span_count;
                    pl->cache_shared = 1;
                    break;
                }
            }
            if (!pl->cache_shared) {
                /* v151: fonte adiada entra so agora. */
                if (pl->sprite >= g->base_sprite_count &&
                    pl->sprite < g->sprite_count &&
                    !g->sprites[pl->sprite].px &&
                    !g->sprites[pl->sprite].scaled &&
                    g->sprites[pl->sprite].w > 0 &&
                    g->sprites[pl->sprite].h > 0) {
                    load_transient_next =
                        sprite_source_deferred(g, pl->sprite);
                    load_sprite_pixels(g, &g->sprites[pl->sprite]);
                    load_transient_next = 0;
                }
                build_placement_cache(g, pl);
                transient_source_done(g, pl->sprite,
                                      pl->cache != NULL);
            }
        }
        maybe_release_sprite_source(g, pl->sprite, 0);
    }
    g->caches_next++;
    if (g->caches_next >= g->level.placement_count)
        release_placement_sources(g);
    return g->level.placement_count - g->caches_next;
}

void rb4_free(Rb4Game *g)
{
    int i;
    for (i = 0; i < g->sprite_count; i++) {
        level_free(g->sprites[i].px);
        level_free(g->sprites[i].scaled);
    }
    for (i = 0; i < g->level.placement_count; i++) {
        if (!g->level.placements[i].cache_shared) {
            level_free(g->level.placements[i].cache);
            level_free(g->level.placements[i].spans);
        }
    }
    for (i = 0; i < 4; i++) {
        level_free(g->level.background.cache[i]);
        level_free(g->level.background.spans[i]);
    }
    free(g->fb);
    memset(screen_block_used, 0, sizeof(screen_block_used));
    memset(g, 0, sizeof(*g));
}

unsigned long long rb4_take_audio_events(Rb4Game *g)
{
    unsigned long long ev = g->audio_events;
    g->audio_events = 0;
    return ev;
}

/* ------------------------------------------------------------------ */
/* Save (personagem + configuracoes)                                   */
/* ------------------------------------------------------------------ */

int rb4_save_format(const Rb4Game *g, char *buf, int buf_len)
{
    int n = snprintf(buf, (size_t)buf_len,
                    "redball4-save v1\n"
                    "personagem=%d\n"
                    "musica=%d\n"
                    "som=%d\n"
                    "controles=%s\n"
                    "idioma=%s\n"
                    "desbloqueadas=%d\n"
                    "medalhas=",
                    g->character, g->music_on ? 1 : 0,
                    g->sound_on ? 1 : 0,
                    g->controls_alt ? "alternativo" : "padrao",
                    g->language == RB4_LANG_ES ? "es" :
                    g->language == RB4_LANG_EN ? "en" : "pt",
                    g->unlocked_levels);
    int i;
    if (n < 0 || n >= buf_len) return n;
    for (i = 0; i < RB4_LEVEL_COUNT && n < buf_len - 4; i++)
        n += snprintf(buf + n, (size_t)(buf_len - n), "%s%d",
                      i ? "," : "", (int)g->medals[i]);
    if (n < buf_len - 56)
        n += snprintf(buf + n, (size_t)(buf_len - n),
                      "\ncenas=%d\nconquistas=%llu\nseq=%d\nfim=1\n",
                      g->scenes_seen, g->achievements,
                      g->save_seq);
    return n;
}

static int save_value_int(const char *text, const char *key, int *out)
{
    char pat[48];
    const char *p;
    snprintf(pat, sizeof(pat), "\n%s=", key);
    p = strstr(text, pat);
    if (p) {
        p += strlen(pat);
    } else {
        snprintf(pat, sizeof(pat), "%s=", key);
        if (strncmp(text, pat, strlen(pat)) != 0) return 0;
        p = text + strlen(pat);
    }
    if (!(*p >= '0' && *p <= '9') && *p != '-') return 0;
    {
        long v = strtol(p, NULL, 10);
        if (v > 1000000L) v = 1000000L;
        if (v < -1000000L) v = -1000000L;
        *out = (int)v;
    }
    return 1;
}

/* v193: mascara dos achId reais do jogo (1-7,22,30,31,34;
 * ver grant_achievement). conquistas=-1/overflow ligava todos
 * os bits via strtoull; agora so digitos, sem overflow e sem
 * bit fora da mascara. */
#define RB4_ACH_MASK ((1ULL<<1)|(1ULL<<2)|(1ULL<<3)|(1ULL<<4)| \
                      (1ULL<<5)|(1ULL<<6)|(1ULL<<7)|(1ULL<<22)| \
                      (1ULL<<30)|(1ULL<<31)|(1ULL<<34))
static int save_ach_value(const char *p, unsigned long long *out)
{
    unsigned long long m = 0;
    if (!(*p >= '0' && *p <= '9')) return 0;
    while (*p >= '0' && *p <= '9') {
        unsigned int d = (unsigned int)(*p - '0');
        if (m > (RB4_ACH_MASK - d) / 10ULL) return 0; /* overflow */
        m = m * 10ULL + d;
        p++;
    }
    if (m & ~RB4_ACH_MASK) return 0;
    *out = m;
    return 1;
}

int rb4_save_parse(Rb4Game *g, const char *text)
{
    int v, applied = 0;
    const char *p;
    if (!text) return 0;
    if (save_value_int(text, "personagem", &v) &&
        v >= 0 && v < RB4_BALL_COUNT) {
        g->character = v;
        g->char_cursor = v;
        applied++;
    }
    if (save_value_int(text, "musica", &v)) {
        g->music_on = v != 0;
        applied++;
    }
    if (save_value_int(text, "som", &v)) {
        g->sound_on = v != 0;
        applied++;
    }
    p = strstr(text, "controles=");
    if (p) {
        p += strlen("controles=");
        if (strncmp(p, "alternativo", 11) == 0) {
            g->controls_alt = 1;
            applied++;
        } else if (strncmp(p, "padrao", 6) == 0) {
            g->controls_alt = 0;
            applied++;
        }
    }
    p = strstr(text, "idioma=");
    if (p) {
        p += strlen("idioma=");
        if (strncmp(p, "es", 2) == 0) {
            g->language = RB4_LANG_ES;
            applied++;
        } else if (strncmp(p, "en", 2) == 0) {
            g->language = RB4_LANG_EN;
            applied++;
        } else if (strncmp(p, "pt", 2) == 0) {
            g->language = RB4_LANG_PT;
            applied++;
        } /* valor invalido: mantem o idioma atual */
    }
    if (save_value_int(text, "desbloqueadas", &v) &&
        v >= 1 && v <= RB4_LEVEL_COUNT) {
        g->unlocked_levels = v;
        applied++;
    }
    if (save_value_int(text, "cenas", &v) && v >= 0 && v < 256) {
        g->scenes_seen = v;
        applied++;
    }
    p = strstr(text, "conquistas=");
    if (p) {
        unsigned long long m;
        p += strlen("conquistas=");
        /* v193: -1/overflow/bit estranho nao aplica nada */
        if (save_ach_value(p, &m)) {
            g->achievements = m;
            applied++;
        }
    }
    p = strstr(text, "medalhas=");
    if (p) {
        int i, validas = 0;
        p += strlen("medalhas=");
        for (i = 0; i < RB4_LEVEL_COUNT; i++) {
            char *end;
            long m = strtol(p, &end, 10);
            if (end == p) break;
            if (m >= 0 && m <= RB4_MEDAL_GOLD) {
                g->medals[i] = (unsigned char)m;
                validas++;
            }
            p = end;
            if (*p == ',') p++;
            else break;
        }
        if (validas > 0) applied++; /* v108: invalida nao bloqueia .bak */
    }
    if (save_value_int(text, "seq", &v) && v >= 0)
        g->save_seq = v; /* v136 */
    if (applied > 0) g->settings_version++;
    return applied;
}

/* v83: diagnostico da ultima gravacao (etapa+errno), para o log
 * do console dizer onde falhou em vez de "sem escrita". */
static char rb4_save_diag_buf[160] = "sem tentativa";
const char *rb4_save_last_diag(void) { return rb4_save_diag_buf; }

static int save_text_complete(const char *text)
{
    /* Completo: marcador novo, ou formato antigo terminando em
     * cenas= (v71-v82). Sem nenhum dos dois = truncado/suspeito. */
    return strstr(text, "fim=1") != NULL ||
           strstr(text, "\ncenas=") != NULL;
}

/* v193: validacao ESTRITA do formato que rb4_save_store grava,
 * em temporaria (nada e aplicado se qualquer campo falhar).
 * Antes, principal "completo" (fim=1) com campos corrompidos
 * (personagem=99, desbloqueadas=999, medalhas=9,9 truncadas)
 * aplicava os campos validos restantes e ignorava o .bak bom
 * de mesmo seq, perdendo o progresso. Agora: estrito valido
 * vence; principal estrito invalido cai p/ .bak estrito valido
 * mesmo com seq igual/menor; nenhum estrito = fallback leniente
 * antigo (legado v71-v82, era 45 fases), tambem em temporaria. */
typedef struct {
    int character, music_on, sound_on, controls_alt, language;
    int unlocked_levels, scenes_seen, save_seq;
    unsigned char medals[RB4_LEVEL_COUNT];
    unsigned long long achievements;
} Rb4SaveFields;

static int save_line_int(const char **pp, const char *key,
                         int lo, int hi, int *out)
{
    const char *p = *pp;
    long v = 0;
    int nd = 0;
    if (strncmp(p, key, strlen(key)) != 0) return 0;
    p += strlen(key);
    if (*p != '=') return 0;
    p++;
    if (!(*p >= '0' && *p <= '9')) return 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        if (v > 100000000L) return 0;
        p++; nd++;
    }
    if (!nd || *p != '\n' || v < lo || v > hi) return 0;
    *out = (int)v;
    *pp = p + 1;
    return 1;
}
static int save_line_token(const char **pp, const char *key,
                           const char *tok)
{
    const char *p = *pp;
    size_t n = strlen(tok);
    if (strncmp(p, key, strlen(key)) != 0) return 0;
    p += strlen(key);
    if (*p != '=') return 0;
    p++;
    if (strncmp(p, tok, n) != 0 || p[n] != '\n') return 0;
    *pp = p + n + 1;
    return 1;
}
static int save_parse_strict(const char *text, Rb4SaveFields *f)
{
    const char *p = text;
    int i;
    if (!text) return 0;
    memset(f, 0, sizeof(*f));
    if (strncmp(p, "redball4-save v1\n", 17) != 0) return 0;
    p += 17;
    if (!save_line_int(&p, "personagem", 0, RB4_BALL_COUNT - 1,
                       &f->character)) return 0;
    if (!save_line_int(&p, "musica", 0, 1, &f->music_on)) return 0;
    if (!save_line_int(&p, "som", 0, 1, &f->sound_on)) return 0;
    if (save_line_token(&p, "controles", "alternativo"))
        f->controls_alt = 1;
    else if (save_line_token(&p, "controles", "padrao"))
        f->controls_alt = 0;
    else return 0;
    if (save_line_token(&p, "idioma", "pt"))
        f->language = RB4_LANG_PT;
    else if (save_line_token(&p, "idioma", "es"))
        f->language = RB4_LANG_ES;
    else if (save_line_token(&p, "idioma", "en"))
        f->language = RB4_LANG_EN;
    else return 0;
    if (!save_line_int(&p, "desbloqueadas", 1, RB4_LEVEL_COUNT,
                       &f->unlocked_levels)) return 0;
    if (strncmp(p, "medalhas=", 9) != 0) return 0;
    p += 9;
    for (i = 0; i < RB4_LEVEL_COUNT; i++) {
        if (!(*p >= '0' && *p <= '9')) return 0;
        if (p[1] >= '0' && p[1] <= '9') return 0; /* 1 digito */
        if (*p - '0' > RB4_MEDAL_GOLD) return 0;
        f->medals[i] = (unsigned char)(*p - '0');
        p++;
        if (i + 1 < RB4_LEVEL_COUNT) {
            if (*p != ',') return 0;
            p++;
        }
    }
    if (*p != '\n') return 0;
    p++;
    if (!save_line_int(&p, "cenas", 0, 255, &f->scenes_seen))
        return 0;
    if (strncmp(p, "conquistas=", 11) != 0) return 0;
    p += 11;
    if (!save_ach_value(p, &f->achievements)) return 0;
    while (*p >= '0' && *p <= '9') p++;
    if (*p != '\n') return 0;
    p++;
    if (!save_line_int(&p, "seq", 0, 100000000, &f->save_seq))
        return 0;
    if (strncmp(p, "fim=1\n", 6) != 0) return 0;
    p += 6;
    if (*p != '\0') return 0; /* fim=1 e o fim, sem resto */
    return 1;
}
static void save_commit(Rb4Game *g, const Rb4SaveFields *f)
{
    g->character = f->character;
    g->char_cursor = f->character;
    g->music_on = f->music_on;
    g->sound_on = f->sound_on;
    g->controls_alt = f->controls_alt;
    g->language = f->language;
    g->unlocked_levels = f->unlocked_levels;
    g->scenes_seen = f->scenes_seen;
    g->achievements = f->achievements;
    memcpy(g->medals, f->medals, sizeof(g->medals));
    g->save_seq = f->save_seq;
    g->settings_version++;
}
/* Parse leniente em temporaria: so comita se aplicar algo
 * (campo corrompido nao mistura metade do principal com o
 * estado atual nem bloqueia o .bak). */
static int save_parse_lenient_temp(Rb4Game *g, const char *text)
{
    /* Snapshot so dos campos do save (Rb4Game inteiro na
     * stack nao cabe no console): restaura se nada aplicar. */
    Rb4SaveFields antes;
    int applied;
    antes.character = g->character;
    antes.music_on = g->music_on;
    antes.sound_on = g->sound_on;
    antes.controls_alt = g->controls_alt;
    antes.language = g->language;
    antes.unlocked_levels = g->unlocked_levels;
    antes.scenes_seen = g->scenes_seen;
    antes.achievements = g->achievements;
    memcpy(antes.medals, g->medals, sizeof(antes.medals));
    antes.save_seq = g->save_seq;
    applied = rb4_save_parse(g, text);
    if (applied <= 0) {
        unsigned ver = g->settings_version;
        save_commit(g, &antes);
        g->settings_version = ver; /* sem mudanca, sem versao */
        return 0;
    }
    return applied;
}

int rb4_save_load(Rb4Game *g, const char *path)
{
    char bak[1088];
    char *text = read_entire_file(path, NULL);
    char *btext;
    Rb4SaveFields fp, fb;
    int strict_p, strict_b, applied;
    snprintf(bak, sizeof(bak), "%s.bak", path);
    btext = read_entire_file(bak, NULL);
    strict_p = text && save_parse_strict(text, &fp);
    strict_b = btext && save_parse_strict(btext, &fb);
    /* v193: estrito valido decide. .bak estrito com seq maior
     * = principal nao gravou (v136); principal estrito invalido
     * com .bak estrito valido = .bak, mesmo seq igual/menor. */
    if (strict_p && strict_b) {
        save_commit(g, fb.save_seq > fp.save_seq ? &fb : &fp);
        free(text); free(btext);
        return 0;
    }
    if (strict_p) { save_commit(g, &fp); free(text); free(btext); return 0; }
    if (strict_b) { save_commit(g, &fb); free(text); free(btext); return 0; }
    /* Nenhum estrito: fallback leniente antigo (legado), em
     * temporaria. .bak completo com seq maior primeiro, mas
     * .bak todo invalido nao descarta o principal (v169). */
    if (text && btext && save_text_complete(text) &&
        save_text_complete(btext)) {
        int seq_p = 0, seq_b = 0;
        save_value_int(text, "seq", &seq_p);
        save_value_int(btext, "seq", &seq_b);
        if (seq_b > seq_p &&
            save_parse_lenient_temp(g, btext) > 0) {
            free(text); free(btext);
            return 0;
        }
    }
    if (text && save_text_complete(text)) {
        applied = save_parse_lenient_temp(g, text);
        if (applied > 0) { free(text); free(btext); return 0; }
    }
    if (btext && save_text_complete(btext)) {
        applied = save_parse_lenient_temp(g, btext);
        if (applied > 0) { free(text); free(btext); return 0; }
    }
    if (!text && !btext) return 1; /* sem save: padroes */
    /* Ultimo recurso: suspeito sem .bak util (ex. era 45
     * fases, sem cenas=): aplica o que der do principal, ou
     * do .bak se o principal nem existir. */
    applied = text ? save_parse_lenient_temp(g, text)
                   : save_parse_lenient_temp(g, btext);
    free(text); free(btext);
    return applied > 0 ? 0 : 1;
}

/* v137: maior seq completo em path/.bak, -1 se nenhum legivel
 * completo (comparar save game:/ x hdd:/ no boot).
 * v193: seq de save estrito valido tem prioridade (principal
 * corrompido com seq=99 nao vence o local bom no boot). */
int rb4_save_peek_seq(const char *path)
{
    char bak[1088];
    char *text;
    Rb4SaveFields f;
    int best = -1, v, i;
    snprintf(bak, sizeof(bak), "%s.bak", path);
    for (i = 0; i < 2; i++) {
        text = read_entire_file(i ? bak : path, NULL);
        if (text && save_parse_strict(text, &f) &&
            f.save_seq > best)
            best = f.save_seq;
        free(text);
    }
    if (best >= 0) return best;
    for (i = 0; i < 2; i++) {
        text = read_entire_file(i ? bak : path, NULL);
        if (text && save_text_complete(text)) {
            v = 0; save_value_int(text, "seq", &v);
            if (v > best) best = v;
        }
        free(text);
    }
    return best;
}

/* v193: ponto seguro de gravacao (ver rb4.h). Fim de fase/cena
 * so gravava ao sair do gameplay (menu/pausa); desligar jogando
 * a fase seguinte perdia medalha/desbloqueio/cena vista. Preto
 * do wipe (FIM stage 1), cena e wipe-in sao fora do gameplay
 * ativo: escrita unica ali, sem hitch jogando nem escrita
 * frequente (save_dirty so sobe em progresso/config). */
int rb4_save_safe_point(const Rb4Game *g)
{
    switch (g->state) {
    case RB4_STATE_MENU:
    case RB4_STATE_PERSONAGENS:
    case RB4_STATE_CONFIG:
    case RB4_STATE_SELETOR:
    case RB4_STATE_PAUSA:
    case RB4_STATE_GAMEOVER:
    case RB4_STATE_CENA:
        return 1;
    case RB4_STATE_FIM:
        return g->transition_stage == 1; /* preto do wipe */
    case RB4_STATE_JOGANDO:
        return g->transition_reveal_t > 0.0f; /* wipe-in */
    }
    return 0;
}

static int save_write_direct(const char *path, const char *buf, int len,
                             const char *etapa)
{
    FILE *f = fopen(path, "w");
    if (!f) {
        snprintf(rb4_save_diag_buf, sizeof(rb4_save_diag_buf),
                 "etapa=fopen-%s errno=%d", etapa, errno);
        return -1;
    }
    if (fwrite(buf, 1, (size_t)len, f) != (size_t)len) {
        int e = errno;
        fclose(f);
        snprintf(rb4_save_diag_buf, sizeof(rb4_save_diag_buf),
                 "etapa=fwrite-%s errno=%d", etapa, e);
        return -1;
    }
    if (fflush(f) != 0) {
        int e = errno;
        fclose(f);
        snprintf(rb4_save_diag_buf, sizeof(rb4_save_diag_buf),
                 "etapa=fflush-%s errno=%d", etapa, e);
        return -1;
    }
    if (fclose(f) != 0) {
        snprintf(rb4_save_diag_buf, sizeof(rb4_save_diag_buf),
                 "etapa=fclose-%s errno=%d", etapa, errno);
        return -1;
    }
    return 0;
}

int rb4_save_store(const Rb4Game *g, const char *path)
{
    /* v83: escrita DIRETA, sem rename. NAO voltar a usar rename:
     * o _rename_r do xexkit e stub ENOSYS (runtime/fs.c), entao a
     * escrita "atomica" da v81/v82 falhava SEMPRE no console e o
     * fallback ainda apagava o save bom (log do Lucas v82:
     * "save NAO gravado" repetido, com log/crash.txt gravando).
     * Protecao sem rename: grava o conteudo completo em .bak
     * ANTES do principal; travar no .bak mantem o principal
     * antigo, travar no principal deixa o .bak novo completo
     * (rb4_save_load cai para ele se faltar o marcador fim=1).
     * E o caminho provado no hardware (v76 gravava assim). */
    char buf[1024], bak[1088];
    int len;
    ((Rb4Game *)g)->save_seq++; /* v136 */
    len = rb4_save_format(g, buf, (int)sizeof(buf));
    int bak_ok;
    if (len <= 0) {
        snprintf(rb4_save_diag_buf, sizeof(rb4_save_diag_buf),
                 "etapa=format len=%d", len);
        return -1;
    }
    snprintf(bak, sizeof(bak), "%s.bak", path);
    bak_ok = save_write_direct(bak, buf, len, "bak") == 0;
    if (save_write_direct(path, buf, len, "principal") != 0)
        return -1; /* diag ja aponta a etapa do principal */
    snprintf(rb4_save_diag_buf, sizeof(rb4_save_diag_buf),
             "ok %d bytes bak=%d", len, bak_ok);
    return 0;
}

/* v169: helper unico "conta p/ medalha". Bomba-arma do chefe
 * e os 2 Boom Boxes injetados no ato C da 45 sao armas, nao
 * pontos: nascem counted=1 (nao somam ao derrotar), mas o
 * total da medalha os contava -- ouro impossivel na 45 sem
 * morrer depois da injecao (a recontagem do respawn somava
 * os lacaios counted). Total, recontagem e derrota usam
 * este helper. */
static int enemy_counts_for_medal(Rb4Game *g, const Rb4Enemy *e)
{
    if (!g->level.boss.present) return 1;
    if (e->type == RB4_ENEMY_BOMB) return 0;
    if (g->level.id == 45 && e->is_minion &&
        e->type == RB4_ENEMY_BOOM) return 0;
    return 1;
}

void rb4_reset_level(Rb4Game *g)
{
    Rb4Level *lv = &g->level;
    int i;
    g->px = lv->spawn_x;
    g->py = lv->spawn_y;
    g->vx = g->vy = 0.0f;
    g->angle = 0.0f;
    g->grounded = 0;
    g->coyote_timer = 0.0f;
    g->jump_buffer_timer = 0.0f;
    g->crate_x = lv->crate_init_x;
    g->crate_y = lv->crate_init_y;
    g->crate_vx = g->crate_vy = 0.0f;
    g->crate_angle = g->crate_ang_vel = 0.0f;
    g->crate_tip_dir = 0;
    g->crate_grounded = 0;
    g->bridge_y = 0.0f;
    g->bridge_vy = 0.0f;
    g->respawn_x = lv->spawn_x;
    g->respawn_y = lv->spawn_y;
    g->respawn_gravity = 1.0f; /* v128 */
    g->checkpoint_x = 0.0f; /* v107: nao vaza entre fases */
    g->invuln_t = 0.0f;
    g->spawn_invuln_t = 0.0f;
    g->deaths = 0; /* v82: nao vaza entre fases */
    /* v82: Boom Boxes injetadas pelo chefe 45 nao vazam entre
     * restarts (enemy_count voltava a crescer ate o cap). */
    if (lv->enemy_count_orig > 0)
        lv->enemy_count = lv->enemy_count_orig;
    g->hurt_blink_t = 0.0f;
    g->conveyor_boost = 0.0f;
    g->drown_t = 0.0f;
    g->death_t = 0.0f; g->death_kind = RB4_DEATH_NONE;
    g->saw_near = 0.0f;
    g->conveyor_near = 0.0f; /* v143: sem vazar som p/ fase sem esteira */
    g->abyss_face = 0; /* v193 */
    g->level_t = 0.0f;
    g->expr_code = 0; /* v137: expressao nao nasce congelada */
    g->sad_t = 0.0f; g->blk_head = 0; memset(g->blk_life, 0, sizeof(g->blk_life)); /* v166 */
    g->door_open_at = -10.0f; /* v112 */
    for (i = 0; i < lv->hazard_count; i++) {
        lv->hazards[i].cx = lv->hazards[i].init_cx;
        lv->hazards[i].cy = lv->hazards[i].init_cy;
        lv->hazards[i].dir = lv->hazards[i].init_dir;
        lv->hazards[i].angle = 0.0f; /* v136: igual ao respawn */
    }
    g->standing_moving = -1;
    for (i = 0; i < lv->coin_count; i++) lv->coins[i].taken = 0;
    for (i = 0; i < lv->enemy_count; i++) {
        Rb4Enemy *e = &lv->enemies[i];
        e->x = e->init_x;
        e->init_y = e->spawn_y;
        e->home_y = e->spawn_y;
        e->y = e->spawn_y;
        e->behavior = e->behavior0;
        e->sprite = e->sprite0;
        e->draw_w = e->draw_w0;
        e->draw_h = e->draw_h0;
        e->alive = 1;
        e->squash_t = 0.0f;
        e->roll_deg = e->roll_base_deg = 0.0f;
        /* v139: dir restaurado ANTES do pivo; com o dir da
         * tentativa anterior o quadrado teleportava ~53 px
         * no 1o passo apos reset/respawn. */
        e->dir = e->init_dir != 0.0f ? e->init_dir : e->dir;
        e->roll_pivot_x = e->x + e->dir * e->w * 0.5f;
        e->roll_ground_y = e->y + e->h * 0.5f;
        e->roll_pause = 0.0f;
        /* v132: fracao do tombo do quadrado/ach tambem zera;
         * phase velha teleportava ~48 px no 1o passo. Outros
         * tipos usam phase como offset/tempo: nao tocar. */
        if (e->type == RB4_ENEMY_SQUARE) e->phase = 0.0f;
        e->vy = 0.0f; e->dropped = e->spawn_y >= 0.0f;
        e->hp = e->hp_max > 0 ? e->hp_max : (e->type == RB4_ENEMY_BLACK ? 2 : 1);
        e->state = 0; e->t = 0.0f; e->fuse_t = 0.0f;
        if (e->behavior0 == RB4_BEHAVIOR_BOMB)
            e->speed = e->speed0; /* v216: desfaz o 2x da carga */
        e->shots_left = e->shots_total;
        if (e->max_x0 > e->min_x0) {
            e->min_x = e->min_x0; e->max_x = e->max_x0;
        }
    }
    for (i = 0; i < lv->enemy_count; i++)
        /* v117: bomba do chefe (45) e arma, nao ponto de
         * medalha; a v116 marcou so o caminho morto das Boom
         * Boxes e o HUD ainda dourava antes de matar o chefe. */
        lv->enemies[i].counted =
            lv->boss.present &&
            lv->enemies[i].type == RB4_ENEMY_BOMB ? 1 : 0;
    for (i = 0; i < lv->checkpoint_count; i++)
        lv->checkpoints[i].active = 0;
    for (i = 0; i < lv->heart_count; i++) lv->hearts[i].taken = 0;
    for (i = 0; i < lv->spring_count; i++) {
        lv->springs[i].anim_t = 0.0f;
        lv->springs[i].x = lv->springs[i].init_x;
        lv->springs[i].y = lv->springs[i].init_y;
    }
    for (i = 0; i < lv->moving_count; i++) {
        lv->moving[i].x = lv->moving[i].prev_x = lv->moving[i].init_x;
        lv->moving[i].y = lv->moving[i].prev_y = lv->moving[i].init_y;
    }
    for (i = 0; i < lv->gate_count; i++) {
        lv->gates[i].open = 0;
        lv->gates[i].open_anim = 0.0f;
    }
    for (i = 0; i < lv->switch_count; i++) lv->switches[i].pressed = 0;
    for (i = 0; i < lv->crate_count; i++) {
        Rb4Crate *c = &lv->crates[i];
        c->x = c->init_x;
        c->y = c->init_y;
        c->vx = c->vy = 0.0f;
        c->angle = c->ang_vel = 0.0f; c->tip_dir = 0;
        c->grounded = 0;
        c->water_sad_done = 0; /* v170: tristeza rearma */
    }
    g->crate_water_sad_done = 0; /* v170 */
    for (i = 0; i < lv->special_count; i++) {
        Rb4Special *sp = &lv->specials[i];
        sp->x = sp->init_x;
        sp->y = sp->init_y;
        /* v55: a fase 5 nao tem gangorra; e uma rampa fixa
         * (Lucas), sem angulo de repouso nem basculamento. */
        sp->angle = 0.0f;
        sp->ang_vel = 0.0f;
        sp->t = 0.0f;
        if (sp->type == RB4_SPECIAL_PLANK) sp->phase = 0.0f;
        sp->state = 0;
        sp->grounded = 0;
        if (sp->type == RB4_SPECIAL_BOULDER ||
            sp->type == RB4_SPECIAL_CART) {
            sp->vx = 0.0f;
            sp->vy = 0.0f;
        }
    }
    g->riding_special = -1;
    if (lv->boss.present) {
        lv->boss.x = lv->boss.init_x;
        lv->boss.y = lv->boss.init_y;
        lv->boss.hp = lv->boss.max_hp;
        lv->boss.dir = -1.0f;
        lv->boss.hurt_t = 0.0f;
        lv->boss.state = 0;
        lv->boss.hurt_t = 0.0f; /* v131: respawn limpo */
        lv->boss.angle = 0.0f;
        lv->boss.state_t = 0.0f;
        lv->boss.defeated = 0;
        lv->boss.phase = 0;
        lv->boss.minions_spawned = 0;
        lv->boss.action_t = 0.0f;
        lv->boss.vy = 0.0f;
        /* v214 (Lucas): chefe 45 entra tombando mais
         * da parede (270 graus nos 300 px ate o canto),
         * sem balancar pros lados como dancando. */
        lv->boss.angle = lv->id == 45
                             ? (lv->boss.init_x > 480.0f ? 270.0f
                                                         : -270.0f)
                             : 0.0f;
        lv->boss.shots_left = 0;
        lv->boss.saw_t = 0.0f;
    }
    /* v207: bomba do chefe 45 so existe no ato C. */
    if (lv->id == 45)
        for (i = 0; i < lv->enemy_count; i++)
            if (lv->enemies[i].type == RB4_ENEMY_BOMB)
                lv->enemies[i].alive = 0;
    v71_reset(g, 1);
    /* v234: o temporizador do freio rapido (v217) vazava
     * da fase anterior p/ o spawn da seguinte (medido no
     * fluxo continuo 4->5: brake_release_t=1,0 no spawn,
     * mudando a aceleracao inicial e derrubando a rota
     * no fosso da fase 5). Estado de movimento zera na
     * entrada da fase, como vx/vy. */
    g->brake_release_t = 0.0f;
    g->stars = 0;
    g->time_s = 0.0f;
    g->flag_anim = 0.0f;
    g->transition_stage = 0;
    g->transition_wait = 0;
    g->transition_black_t = 0.0f;
    g->transition_reveal_t = 0.0f; /* v84: nao vaza p/ proxima fase */
    g->confirm_flash_t = 0.0f;
    g->confirm_pending = 0;
    update_camera_ex(g, 1);
}

int rb4_medal_for(int stars, int total)
{
    /* v73: pontos = estrelas + inimigos derrotados;
     * ouro 100%, prata 66-99%, bronze 33-65%. */
    if (total <= 0 || stars <= 0) return RB4_MEDAL_NONE;
    if (stars >= total) return RB4_MEDAL_GOLD;
    if (stars * 100 >= total * 66) return RB4_MEDAL_SILVER;
    if (stars * 100 >= total * 33) return RB4_MEDAL_BRONZE;
    return RB4_MEDAL_NONE;
}

void rb4_preload_character_expressions(Rb4Game *g) /* v140 */
{
    static const char *const estados[4] = {
        "baixo", "dor", "medo", "surpresa"
    };
    static const int frames[4] = { 6, 5, 6, 4 };
    int ei, fi;
    char nm[48];
    for (ei = 0; ei < 4; ei++)
        for (fi = 0; fi < frames[ei]; fi++) {
            snprintf(nm, sizeof(nm), "rb4-jogador-%d-%s-%d",
                     g->character, estados[ei], fi);
            ensure_sprite(g, nm, 120, 120);
        }
    for (fi = 0; fi < 4; fi++) {
        snprintf(nm, sizeof(nm), "rb4-splash-%d", fi);
        ensure_sprite(g, nm, 64, 64);
    }
}
static void start_level_ex(Rb4Game *g, int restart)
{
    /* v106: carga falhou (copia parcial no pendrive): nao entra
     * em gameplay hibrido; volta ao seletor com aviso. */
    if (g->loaded_level != g->current_level &&
        rb4_load_level(g, g->current_level) != 0) {
        selector_sync_to_level(g, g->current_level);
        g->selector_notice = 2;
        g->selector_notice_t = 2.0f;
        g->state = RB4_STATE_SELETOR;
        return;
    }
    /* v106: personagem trocado com fase residente: expressoes
     * fora do render (sem IO no desenho). */
    rb4_preload_character_expressions(g);
    rb4_reset_level(g);
    /* v82: titulo NIVEL tambem entrando pelo seletor/cena
     * (antes so na transicao de fim de fase). */
    g->level_title_t = g->level.boss.present ? 0.0f : 2.2f; /* v100: chefe sem titulo */
    /* v82: janela segura cobre intro do chefe (1,5 s) + passagem
     * da serra/prensa pelo spawn (30: serra sobre o spawn ate
     * ~1,54 s; 45: prensa no fundo ate ~1,68 s apos a intro).
     * Antes invuln de 1 s expirava na intro e o spawn matava. */
    g->spawn_invuln_t = g->level.boss.present ? 3.3f : 1.0f;
    g->invuln_t = g->spawn_invuln_t;
    /* restart: 0 entrada normal, 1 restart (so RESET, v106),
     * 2 entrada vinda de cena de intro. v187 (Lucas): depois
     * da cena do inicio, ao entrar na fase tocava o som de
     * passar de fase (LEVEL/nivel.pcm) -- tirar so esse
     * disparo; entrada direta/passagem mantem LEVEL e o fim
     * de fase mantem WIN (finish_level). */
    if (restart == 0)
        g->audio_events |= RB4_SFX_LEVEL;
    if (restart != 1 && g->level.boss.present)
        g->audio_events |= RB4_SFX_BOSS_GRRR;
    g->lives = RB4_MAX_LIVES;
    g->last_medal = RB4_MEDAL_NONE;
    g->state = RB4_STATE_JOGANDO;
}
void rb4_start_level(Rb4Game *g) { start_level_ex(g, 0); }
/* v187: entrada na fase logo apos cena de intro, sem LEVEL. */
static void start_level_apos_cena(Rb4Game *g)
{ start_level_ex(g, 2); }

/* Perdeu um coracao: renasce no checkpoint/inicio. v141 (video
 * mundo 4, fase 59): no original as estrelas reaparecem e a
 * barra de medalha zera ao renascer; inimigos comuns tambem
 * voltam sem contar. Lacaios de chefe ja vencidos, HP/fase do
 * chefe, chaves/portas abertas e checkpoint ficam (sem
 * softlock nem ouro impossivel). */
static void respawn_after_fall(Rb4Game *g)
{
    /* v50: renascer restaura carrinhos/pedra/caixa/inimigos
     * (senao o carrinho da fase 5 fica no fim da pista e a
     * fase trava); estrelas e checkpoint ficam. */
    Rb4Level *lv = &g->level;
    int i;
    for (i = 0; i < lv->special_count; i++) {
        Rb4Special *sp = &lv->specials[i];
        sp->x = sp->init_x; sp->y = sp->init_y;
        sp->vx = sp->vy = 0.0f;
        sp->angle = 0.0f;
        sp->ang_vel = sp->t = sp->phase = 0.0f;
        sp->state = 0; sp->grounded = 0;
    }
    for (i = 0; i < lv->crate_count; i++) {
        Rb4Crate *c = &lv->crates[i];
        c->x = c->init_x; c->y = c->init_y;
        c->vx = c->vy = c->angle = c->ang_vel = 0.0f; c->tip_dir = 0;
        c->grounded = 0;
        c->water_sad_done = 0; /* v170: tristeza rearma */
    }
    g->crate_water_sad_done = 0; /* v170 */
    if (lv->crate_count > 0) {
        g->crate_x = lv->crates[0].x;
        g->crate_y = lv->crates[0].y;
        g->crate_vx = g->crate_vy = 0.0f;
        g->crate_angle = g->crate_ang_vel = 0.0f; g->crate_tip_dir = 0;
    }
    for (i = 0; i < lv->enemy_count; i++) {
        Rb4Enemy *e = &lv->enemies[i];
        e->x = e->init_x;
        e->init_y = e->spawn_y; e->home_y = e->spawn_y;
        e->y = e->spawn_y;
        e->behavior = e->behavior0;
        e->sprite = e->sprite0;
        e->draw_w = e->draw_w0; e->draw_h = e->draw_h0;
        /* v102: lacaios ja vencidos (chefe fase 2) nao voltam
         * no respawn; na fase 1 o retry reseta normalmente. */
        /* v123: lacaio nao derrotado volta vivo no respawn e
         * nunca conta sem ser derrotado (ouro so a 100%). */
        e->alive = !(e->is_minion && e->counted);
        /* v141: inimigo comum volta sem contar p/ medalha;
         * lacaio vencido (nao volta) e bomba-arma mantem. */
        if (!e->is_minion &&
            !(lv->boss.present && e->type == RB4_ENEMY_BOMB))
            e->counted = 0;
        e->squash_t = 0.0f;
        e->roll_deg = e->roll_base_deg = 0.0f;
        /* v139: dir restaurado ANTES do pivo; com o dir da
         * tentativa anterior o quadrado teleportava ~53 px
         * no 1o passo apos reset/respawn. */
        e->dir = e->init_dir != 0.0f ? e->init_dir : e->dir;
        e->roll_pivot_x = e->x + e->dir * e->w * 0.5f;
        e->roll_ground_y = e->y + e->h * 0.5f;
        e->roll_pause = 0.0f;
        if (e->type == RB4_ENEMY_SQUARE) e->phase = 0.0f; /* v132 */
        e->vy = 0.0f; e->dropped = e->spawn_y >= 0.0f;
        e->hp = e->hp_max > 0 ? e->hp_max : (e->type == RB4_ENEMY_BLACK ? 2 : 1);
        e->state = 0; e->t = 0.0f; e->fuse_t = 0.0f;
        e->speed = e->speed0; /* v225: desfaz 2x/capacete */
        e->shots_left = e->shots_total;
        if (e->max_x0 > e->min_x0) {
            e->min_x = e->min_x0; e->max_x = e->max_x0;
        }
    }
    if (lv->id == 45 && lv->boss.phase < 2)
        for (i = 0; i < lv->enemy_count; i++)
            if (lv->enemies[i].type == RB4_ENEMY_BOMB)
                lv->enemies[i].alive = 0;
    g->riding_special = -1;
    /* v141: estrelas reaparecem e a medalha recomeca (video
     * fase 59); pontos de lacaios ja vencidos sao mantidos
     * porque eles nao voltam. Titulo da fase reaparece. */
    for (i = 0; i < lv->coin_count; i++) lv->coins[i].taken = 0;
    g->stars = 0;
    g->enemies_defeated = 0;
    for (i = 0; i < lv->enemy_count; i++)
        if (lv->enemies[i].is_minion && lv->enemies[i].counted &&
            enemy_counts_for_medal(g, &lv->enemies[i]))
            g->enemies_defeated++;
    if (!lv->boss.present) g->level_title_t = 2.2f;
    /* v82 (P0): respawn reseta o mundo cronometrado -- serras,
     * ciclo das prensas/lifts (em v71_reset), angulo de laser e
     * level_t. Sem isto cada tentativa nascia numa fase
     * diferente do perigo (arenas 30/45 matavam no respawn). */
    for (i = 0; i < lv->hazard_count; i++) {
        lv->hazards[i].cx = lv->hazards[i].init_cx;
        lv->hazards[i].cy = lv->hazards[i].init_cy;
        lv->hazards[i].x = lv->hazards[i].init_x;
        lv->hazards[i].y = lv->hazards[i].init_y;
        lv->hazards[i].dir = lv->hazards[i].init_dir;
        lv->hazards[i].angle = 0.0f; /* v131 serra respawn */
    }
    g->level_t = 0.0f;
    g->expr_code = 0; /* v137: expressao nao nasce congelada */
    g->sad_t = 0.0f; g->blk_head = 0; memset(g->blk_life, 0, sizeof(g->blk_life)); /* v166 */
    g->door_open_at = -10.0f; /* v112 */
    g->conveyor_boost = 0.0f;
    v71_reset(g, 0);
    if (lv->boss.present && !lv->boss.defeated) {
        /* v82: chefe volta a posicao inicial no respawn (HP/fase
         * mantidos): sem isto ele acampava no spawn e a arena
         * 30 dava game over idle mesmo com serras resetadas. */
        lv->boss.x = lv->boss.init_x;
        lv->boss.y = lv->boss.init_y;
        /* v124: ato de prensas do chefe 45 e sem chefe em cena;
         * respawn nao recoloca ele na arena nem roda intro. */
        if (((lv->id - 1) / 15 + 1 == 3 ||
             (lv->id - 1) / 15 + 1 == 4) && lv->boss.phase == 1)
            lv->boss.x = lv->boss.min_x - 420.0f; /* v126: idem 60 */
        lv->boss.state = 0;
        /* v207 chefe 45 (video do Lucas): morrer no ato das
         * prensas reinicia os 5 padroes (1,8 s ate o 1o);
         * nos atos com chefe ele volta pelo lado do ciclo. */
        if ((lv->id - 1) / 15 + 1 == 3 && lv->boss.phase == 1) {
            lv->boss.state = 3;
            lv->boss.state_t = 1.6f;
            lv->boss.action_t = 0.0f;
            lv->boss.shots_left = 0;
        } else if ((lv->id - 1) / 15 + 1 == 3) {
            int esquerda = lv->boss.phase == 2
                               ? lv->boss.hp == 2
                               : (lv->boss.hp & 1);
            lv->boss.x = esquerda ? -150.0f : lv->boss.init_x;
            lv->boss.state_t = 0.0f;
            lv->boss.action_t = 0.0f;
            lv->boss.shots_left = 0;
        }
        /* v118: chefe 45 mantem relogio do ato (morrer
         * reiniciava os 18/24 s e o ato nunca avancava). */
        if (!(((lv->id - 1) / 15 + 1 == 3 && lv->boss.phase == 1) ||
              ((lv->id - 1) / 15 + 1 == 4 && lv->boss.phase == 1)))
            lv->boss.state_t = 0.0f;
        /* v103: resgate 75 mantem gaiola descida, sem repetir
         * intro/grunhido ao morrer coletando chaves. */
        if (lv->boss.phase != 3 &&
            !(((lv->id - 1) / 15 + 1 == 3 ||
               (lv->id - 1) / 15 + 1 == 4) && lv->boss.phase == 1)) {
            if (!(((lv->id - 1) / 15 + 1 == 3 && lv->boss.phase == 1) ||
                  ((lv->id - 1) / 15 + 1 == 4 && lv->boss.phase == 1)))
                lv->boss.action_t = 0.0f; /* v118 */
            g->audio_events |= RB4_SFX_BOSS_GRRR; g->boss_intro_t = 90;
        }
        lv->boss.vy = 0.0f;
        /* v132: respawn limpo tambem apos morte (a v131 so
         * zerava no reset total): hurt_t velho fazia a prensa
         * do ato A do chefe 45 atravessar sem dano e angle
         * velho reentrava tombado. HP/fase/relogios ficam. */
        lv->boss.hurt_t = 0.0f;
        /* v214: reentra tombando mais da parede. */
        lv->boss.angle = lv->id == 45 && lv->boss.phase != 1
                             ? (lv->boss.x > 480.0f ? 270.0f : -270.0f)
                             : 0.0f;
    }
    g->px = g->respawn_x;
    g->py = g->respawn_y;
    /* v128: checkpoint em area de gravidade invertida (57/58)
     * renasce de cabeca para baixo, do lado certo da laje;
     * v71_reset acabou de por gravity_dir=+1. */
    g->gravity_dir = g->respawn_gravity < 0.0f ? -1.0f : 1.0f;
    g->spawn_invuln_t = lv->boss.present ? 3.3f : 1.0f;
    g->invuln_t = g->spawn_invuln_t;
    g->hurt_blink_t = 0.0f; /* respawn nao pisca (v81) */
    g->standing_moving = -1;
    g->vx = g->vy = 0.0f;
    g->grounded = 0;
    g->coyote_timer = 0.0f;
    g->jump_buffer_timer = 0.0f;
    g->bridge_y = 0.0f;
    g->bridge_vy = 0.0f;
    /* v193: respawn sem loop de serra/esteira nem cara de
     * medo vazando 1 frame (recalcula no 1o passo jogando). */
    g->saw_near = 0.0f;
    g->conveyor_near = 0.0f;
    g->abyss_face = 0;
    update_camera_ex(g, 1);
}

/* ------------------------------------------------------------------ */
/* Fisica / colisao                                                    */
/* ------------------------------------------------------------------ */

/* Ponto mais proximo do segmento (independe da direcao x1->x2). */
static void closest_on_segment(float px, float py, const Rb4Segment *s,
                               float *out_x, float *out_y)
{
    float dx = s->x2 - s->x1;
    float dy = s->y2 - s->y1;
    float len2 = dx * dx + dy * dy;
    float t = 0.0f;
    if (len2 > 0.0001f)
        t = clampf(((px - s->x1) * dx + (py - s->y1) * dy) / len2, 0.0f, 1.0f);
    *out_x = s->x1 + dx * t;
    *out_y = s->y1 + dy * t;
}

/* Ponte de troncos: extensao e deflexao maxima (px logicos). */
#define RB4_BRIDGE_MAX 12.0f

float rb4_bridge_deflection(const Rb4Game *g, float x)
{
    float t, x0 = g->level.bridge_x0, x1 = g->level.bridge_x1;
    if (x1 <= x0 || x <= x0 || x >= x1) return 0.0f;
    t = (x - x0) / (x1 - x0);
    return g->bridge_y * sinf(t * (float)M_PI);
}

/* Segmento efetivo: segmentos da ponte descem conforme a deflexao
 * nas suas pontas (as pontas da ponte ficam fixas: seno ~0 nelas). */
static void effective_segment(const Rb4Game *g, const Rb4Segment *s,
                              Rb4Segment *out)
{
    *out = *s;
    if (s->is_bridge) {
        out->y1 += rb4_bridge_deflection(g, s->x1);
        out->y2 += rb4_bridge_deflection(g, s->x2);
    }
}

int rb4_terrain_surface_y(const Rb4Game *g, float x, float y_min, float y_max,
                          float *out_y)
{
    int i, found = 0;
    float best = 0.0f;
    for (i = 0; i < g->level.segment_count; i++) {
        Rb4Segment eff;
        const Rb4Segment *s = &eff;
        float lo, hi;
        effective_segment(g, &g->level.segments[i], &eff);
        lo = s->x1 < s->x2 ? s->x1 : s->x2;
        float y;
        hi = s->x1 < s->x2 ? s->x2 : s->x1;
        if (hi - lo < 8.0f) continue;          /* parede */
        if (x < lo || x > hi) continue;
        y = s->y1 + (s->y2 - s->y1) * ((x - s->x1) / (s->x2 - s->x1));
        if (y < y_min || y > y_max) continue;
        if (!found || y < best) { best = y; found = 1; }
    }
    if (found && out_y) *out_y = best;
    return found;
}

/* v128: face inferior (teto) sob x: maior y da faixa, para o
 * respawn de checkpoint com gravidade invertida (57/58). */
static int terrain_ceiling_y(const Rb4Game *g, float x, float y_min,
                             float y_max, float *out_y)
{
    int i, found = 0;
    float best = 0.0f;
    for (i = 0; i < g->level.segment_count; i++) {
        Rb4Segment eff;
        const Rb4Segment *s = &eff;
        float lo, hi, y;
        effective_segment(g, &g->level.segments[i], &eff);
        lo = s->x1 < s->x2 ? s->x1 : s->x2;
        hi = s->x1 < s->x2 ? s->x2 : s->x1;
        if (hi - lo < 8.0f) continue;
        if (x < lo || x > hi) continue;
        y = s->y1 + (s->y2 - s->y1) * ((x - s->x1) / (s->x2 - s->x1));
        if (y < y_min || y > y_max) continue;
        if (!found || y > best) { best = y; found = 1; }
    }
    if (found && out_y) *out_y = best;
    return found;
}

/* Resolve circulo do jogador contra todos os segmentos. */
static void collide_player_terrain(Rb4Game *g)
{
    float r = g->level.player_radius;
    int i, iter;
    for (iter = 0; iter < 3; iter++) {
        int any = 0;
        for (i = 0; i < g->level.segment_count; i++) {
            Rb4Segment eff;
            const Rb4Segment *s = &eff;
            float cx, cy, dx, dy, dist2;
            const Rb4Segment *raw = &g->level.segments[i];
            float m = r + 16.0f; /* v104: rejeita por bbox antes
                                  * de copiar o segmento (m4) */
            if (!raw->is_bridge &&
                (g->px < raw->minx - m || g->px > raw->maxx + m ||
                 g->py < raw->miny - m || g->py > raw->maxy + m))
                continue;
            effective_segment(g, raw, &eff);
            if (!player_filter(g, s->cat, s->mask)) continue;
            /* v110: descendo escada pelo topo (segurar baixo
             * fora do sensor): atravessa a plataforma do topo
             * na faixa da escada, sem softlock. */
            if (g->stairs_drop_t > 0.0f &&
                g->px >= g->stairs_drop_x0 &&
                g->px <= g->stairs_drop_x1 &&
                fabsf(s->y1 - g->stairs_drop_y) < 28.0f &&
                fabsf(s->y2 - g->stairs_drop_y) < 28.0f)
                continue;
            if (s->kind == 1 || s->one_side) {
                /* Pranchinha: so colide por cima. A mesa da fase 3
                 * e kind 2 (v38, Lucas): solida de verdade, sem
                 * atravessar por baixo nem pelas pernas.
                 * Construcao (mesa/pranchinha, v36 auditoria de
                 * colisoes): so colide por cima, como plataforma.
                 * A perna/escora nao bloqueia a passagem por
                 * baixo — antes o jogador nao entrava embaixo da
                 * mesa da fase 3 e ficava preso no bolso entre a
                 * mesa e a parede. */
                float lo = s->x1 < s->x2 ? s->x1 : s->x2;
                float hi = s->x1 < s->x2 ? s->x2 : s->x1;
                float qx = clampf(g->px, lo, hi);
                float sy = hi > lo
                    ? s->y1 + (s->y2 - s->y1) *
                          ((qx - s->x1) / (s->x2 - s->x1))
                    : s->y1;
                if (g->gravity_dir > 0.0f) {
                    if (g->vy < -80.0f || g->py + r > sy + 20.0f)
                        continue;
                } else {
                    if (g->vy > 80.0f || g->py - r < sy - 20.0f)
                        continue;
                }
            }
            /* Rejeicao barata por caixa envolvente expandida. */
            float lo_x = (s->x1 < s->x2 ? s->x1 : s->x2) - r;
            float hi_x = (s->x1 < s->x2 ? s->x2 : s->x1) + r;
            float lo_y = (s->y1 < s->y2 ? s->y1 : s->y2) - r;
            float hi_y = (s->y1 < s->y2 ? s->y2 : s->y1) + r;
            if (g->px < lo_x || g->px > hi_x || g->py < lo_y || g->py > hi_y)
                continue;
            closest_on_segment(g->px, g->py, s, &cx, &cy);
            dx = g->px - cx;
            dy = g->py - cy;
            dist2 = dx * dx + dy * dy;
            if (dist2 >= r * r) continue;
            if (dist2 < 0.0001f) {
                /* Centro sobre o segmento: empurra contra a gravidade. */
                g->py = cy - r * g->gravity_dir;
                if (g->vy * g->gravity_dir > 0.0f) g->vy = 0.0f;
                g->grounded = 1;
                any = 1;
                continue;
            }
            {
                float dist = sqrtf(dist2);
                float nx = dx / dist;
                float ny = dy / dist;
                float vn = g->vx * nx + g->vy * ny;
                g->px = cx + nx * r;
                g->py = cy + ny * r;
                if (vn < 0.0f) {
                    g->vx -= vn * nx;
                    g->vy -= vn * ny;
                }
                if (ny * g->gravity_dir < -0.5f) g->grounded = 1; /* chao */
                any = 1;
            }
        }
        if (!any) break;
    }
    /* Trava anti-atravessar (v34, foto do Lucas na fase 3): no
     * canto pedra+parede+chao a resolucao circulo-segmento pode
     * empurrar o centro do jogador para baixo da linha do chao e
     * ele afunda/atravessa o terreno. Se o fundo do jogador
     * passou da superficie de terreno (kind 0, inclinacao suave)
     * sob ele, levanta de volta para cima dela. Construcoes
     * (kind 1, ex. mesa) nao entram: passar por baixo continua
     * valendo. */
    {
        float best = 0.0f;
        int found = 0;
        for (i = 0; i < g->level.segment_count; i++) {
            Rb4Segment eff;
            const Rb4Segment *s = &eff;
            float lo, hi, y;
            const Rb4Segment *raw = &g->level.segments[i];
            /* v105: rejeita por bbox crua antes de copiar
             * (m4 era o gargalo; resultado identico). */
            if (raw->kind != 0 || raw->is_bridge) continue;
            if (g->px < raw->minx - 30.0f ||
                g->px > raw->maxx + 30.0f ||
                raw->maxy < g->py - 140.0f ||
                raw->miny > g->py + r + 36.0f)
                continue;
            effective_segment(g, raw, &eff);
            if (s->kind != 0 || s->is_bridge) continue;
            if (!player_filter(g, s->cat, s->mask)) continue;
            lo = s->x1 < s->x2 ? s->x1 : s->x2;
            hi = s->x1 < s->x2 ? s->x2 : s->x1;
            if (hi - lo < 40.0f) continue;      /* parede */
            if (g->px < lo - 30.0f || g->px > hi + 30.0f) continue;
            if (fabsf(s->y2 - s->y1) > (hi - lo) * 0.35f) continue;
            {
                float qx = clampf(g->px, lo, hi);
                y = s->y1 + (s->y2 - s->y1) *
                    ((qx - s->x1) / (s->x2 - s->x1));
            }
            /* Superficie abaixo do centro, ou acima dele so
             * se no subpasso anterior ele estava acima dela
             * (v108 fase 13: prancha espremia atraves do
             * terreno e a trava nao achava a superficie). */
            if (y < g->py - 140.0f || y > g->py + r + 36.0f)
                continue;
            /* v110: trava nao levanta quem desce a escada
             * pelo topo (superficie do topo da escada). */
            if (g->stairs_drop_t > 0.0f &&
                g->px >= g->stairs_drop_x0 &&
                g->px <= g->stairs_drop_x1 &&
                fabsf(y - g->stairs_drop_y) < 28.0f)
                continue;
            if (y < g->py + 2.0f && g->prev_py >= y) continue;
            if (!found || y < best) { best = y; found = 1; }
        }
        /* Perto de uma pedra empurravel o espremimento acontece
         * com o centro ainda acima da linha: trava mais cedo.
         * Longe dela, so no afundamento profundo, para nao
         * interferir em pousos normais. */
        {
            int perto_pedra = 0, j;
            float margem;
            for (j = 0; j < g->level.special_count; j++) {
                const Rb4Special *sp = &g->level.specials[j];
                float dx, dy, rr;
                if (sp->type != RB4_SPECIAL_BOULDER) continue;
                dx = g->px - sp->x;
                dy = g->py - sp->y;
                rr = r + sp->r + 12.0f;
                if (dx * dx + dy * dy < rr * rr) perto_pedra = 1;
            }
            for (j = 0; j < g->level.segment_count; j++) {
                const Rb4Segment *s = &g->level.segments[j];
                float cx, cy, dx, dy;
                float mm = r + 12.0f; /* v105: bbox antes */
                if (!s->is_bridge &&
                    (g->px < s->minx - mm || g->px > s->maxx + mm ||
                     g->py < s->miny - mm || g->py > s->maxy + mm))
                    continue;
                if (fabsf(s->y2 - s->y1) <
                    fabsf(s->x2 - s->x1) * 1.2f)
                    continue;
                closest_on_segment(g->px, g->py, s, &cx, &cy);
                dx = g->px - cx;
                dy = g->py - cy;
                if (dx * dx + dy * dy < (r + 12.0f) * (r + 12.0f))
                    perto_pedra = 1;    /* canto com parede */
            }
            margem = perto_pedra ? 20.0f : 8.0f;
            if (g->gravity_dir > 0.0f && found && g->py + r > best + 3.0f &&
                (g->py > best - margem || g->prev_py < best) &&
                g->py < best + (g->prev_py < best ? 140.0f : 30.0f) &&
                g->vy >= 0.0f) {
                g->py = best - r;
                if (g->vy > 0.0f) g->vy = 0.0f;
                g->grounded = 1;
            }
            /* v134: espelho p/ gravidade invertida (fases
             * 56-60): a trava so existia p/ gravidade normal e
             * no canto teto+parede a resolucao podia empurrar o
             * centro atraves da face inferior do teto. */
            if (g->gravity_dir < 0.0f) {
                float teto = 0.0f;
                int achou = 0, k;
                for (k = 0; k < g->level.segment_count; k++) {
                    Rb4Segment eff;
                    const Rb4Segment *raw = &g->level.segments[k];
                    float lo, hi, y, qx;
                    if (raw->kind != 0 || raw->is_bridge) continue;
                    if (g->px < raw->minx - 30.0f ||
                        g->px > raw->maxx + 30.0f ||
                        raw->miny > g->py + 140.0f ||
                        raw->maxy < g->py - r - 36.0f)
                        continue;
                    effective_segment(g, raw, &eff);
                    if (eff.kind != 0 || eff.is_bridge) continue;
                    if (!player_filter(g, eff.cat, eff.mask))
                        continue;
                    lo = eff.x1 < eff.x2 ? eff.x1 : eff.x2;
                    hi = eff.x1 < eff.x2 ? eff.x2 : eff.x1;
                    if (hi - lo < 40.0f) continue;
                    if (g->px < lo - 30.0f || g->px > hi + 30.0f)
                        continue;
                    if (fabsf(eff.y2 - eff.y1) > (hi - lo) * 0.35f)
                        continue;
                    qx = clampf(g->px, lo, hi);
                    y = eff.y1 + (eff.y2 - eff.y1) *
                        ((qx - eff.x1) / (eff.x2 - eff.x1));
                    if (y > g->py + 140.0f || y < g->py - r - 36.0f)
                        continue;
                    if (y > g->py - 2.0f && g->prev_py <= y)
                        continue;
                    if (!achou || y > teto) { teto = y; achou = 1; }
                }
                if (achou && g->py - r < teto - 3.0f &&
                    (g->py < teto + margem || g->prev_py > teto) &&
                    g->py > teto - (g->prev_py > teto ? 140.0f
                                                      : 30.0f) &&
                    g->vy <= 0.0f) {
                    g->py = teto + r;
                    if (g->vy < 0.0f) g->vy = 0.0f;
                    g->grounded = 1;
                }
            }
        }
    }
}

static int segment_intersects_rect(const Rb4Segment *s,
                                   float rx, float ry, float rw, float rh)
{
    /* Liang-Barsky */
    float dx = s->x2 - s->x1;
    float dy = s->y2 - s->y1;
    float t0 = 0.0f, t1 = 1.0f;
    float p[4], q[4];
    int i;
    p[0] = -dx; q[0] = s->x1 - rx;
    p[1] = dx;  q[1] = (rx + rw) - s->x1;
    p[2] = -dy; q[2] = s->y1 - ry;
    p[3] = dy;  q[3] = (ry + rh) - s->y1;
    for (i = 0; i < 4; i++) {
        if (fabsf(p[i]) < 0.00001f) {
            if (q[i] < 0.0f) return 0;
        } else {
            float t = q[i] / p[i];
            if (p[i] < 0.0f) { if (t > t1) return 0; if (t > t0) t0 = t; }
            else             { if (t < t0) return 0; if (t < t1) t1 = t; }
        }
    }
    return 1;
}

static void plank_free_end(const Rb4Special *sp,
                           float *ex, float *ey);

/* v165 (Lucas: caixa derrubada encostada na parede fica
 * presa e nao empurra): parede ingreme so bloqueia se o
 * movimento AUMENTA a penetracao. Caixa ja embutida na
 * parede (caiu encostada) pode sair empurrada para longe
 * dela, de qualquer lado. */
static int crate_wall_blocked(Rb4Game *g, float old_x, float new_x)
{
    Rb4Level *lv = &g->level;
    int i;
    for (i = 0; i < lv->segment_count; i++) {
        const Rb4Segment *s = &lv->segments[i];
        float sdx = fabsf(s->x2 - s->x1);
        float sdy = fabsf(s->y2 - s->y1);
        float seg_x;
        if (sdy < sdx * 0.8f) continue;
        /* v236 (Lucas fase 4): borda direita do buraco
         * (x 4840..4920) nao trava a caixa empurrada
         * sobre a pedra-ponte; o apoio do terreno a
         * levanta pela borda. Parede do penhasco final
         * e outras fases intactas. */
        if (lv->id == 4 && (s->x1 + s->x2) * 0.5f > 4830.0f &&
            (s->x1 + s->x2) * 0.5f < 4930.0f &&
            g->crate_y > 380.0f)
            continue;
        if (!segment_intersects_rect(s, new_x + 4.0f,
                                     g->crate_y + 10.0f,
                                     lv->crate_w - 8.0f,
                                     lv->crate_h - 20.0f))
            continue;
        if (!segment_intersects_rect(s, old_x + 4.0f,
                                     g->crate_y + 10.0f,
                                     lv->crate_w - 8.0f,
                                     lv->crate_h - 20.0f))
            return 1; /* entrou na parede agora */
        /* Ja estava embutida: so bloqueia se aprofundar. */
        seg_x = (s->x1 + s->x2) * 0.5f;
        if (fabsf(new_x + lv->crate_w * 0.5f - seg_x) <
            fabsf(old_x + lv->crate_w * 0.5f - seg_x) - 0.01f)
            return 1;
    }
    return 0;
}

static void update_crate(Rb4Game *g, float dt)
{
    Rb4Level *lv = &g->level;
    float prev_bottom, bottom, support;
    Rb4Body *sup_body = NULL; /* v235: apoio em body */
    int i;
    if (!lv->has_crate) return;
    /* v166: carga de tombo decai sem empurrao; cooldown
     * apos assentar evita re-tombar em cadeia.
     * v183 (Lucas: caixa virando sozinha): decaimento
     * 0,25 -> 0,50/s com limiar 0,45 -> 0,30 (ver
     * crate_try_tip): o tempo de empurrao continuo p/
     * tombar continua ~0,6 s, mas empurrao parcial
     * solto apaga em ~0,3 s -- empurra-solta-empurra
     * nao acumula carga ate tombar "sozinha". */
    if (g->crate_tip_charge > 0.0f) {
        g->crate_tip_charge -= dt * 0.50f;
        if (g->crate_tip_charge < 0.0f) g->crate_tip_charge = 0.0f;
    }
    if (g->crate_tip_cooldown > 0.0f)
        g->crate_tip_cooldown -= dt;
    /* v184 (Lucas: "a caixa esta do mesmo jeito"): o
     * contato empurrando e renovado a cada subpasso de
     * colisao (crate_push_torque); sem renovacao ele
     * expira e o tombo para/volta (ver abaixo). */
    if (g->crate_tip_contact > 0.0f)
        g->crate_tip_contact -= dt;

    /* v165 (Lucas: no original a caixa tem mais
     * "flexibilidade", mexe de qualquer lado e as vezes
     * vira de lado batendo as quinas no chao, quase como
     * o quadrado): tombo sobre a quina inferior na
     * direcao do empurrao. Centro gira em torno do pivo
     * (quina), gravidade freia ate 45 graus e acelera
     * depois; assenta na face seguinte avancando uma
     * largura, ou volta se o empurrao foi fraco. So no
     * chao plano (prancha/pedra/agua mantem o apoio
     * antigo, sem tombo). */
    if (g->crate_tip_dir != 0) {
        float a = lv->crate_w * 0.5f, b = lv->crate_h * 0.5f;
        float dir = (float)g->crate_tip_dir;
        float base = g->crate_tip_base; /* face de partida */
        float theta = (g->crate_angle - base) * dir;
        float cx = g->crate_x + a, cy = g->crate_y + b;
        float cs, sn, ox, oy, piv_x, piv_y, surf;
        if (theta < 0.0f) theta = 0.0f;
        /* pivo = quina inferior na direcao do tombo */
        cs = cosf(dir * theta); sn = sinf(dir * theta);
        ox = -dir * a; oy = -b; /* pivo -> centro, theta=0 */
        piv_x = cx - (ox * cs - oy * sn);
        piv_y = cy - (ox * sn + oy * cs);
        if (!rb4_terrain_surface_y(g, piv_x, piv_y - 30.0f,
                                   piv_y + 46.0f, &surf) ||
            surf > piv_y + 24.0f) {
            g->crate_tip_dir = 0; /* pivo sobre o vazio: cai */
        } else {
            float diag = sqrtf(a * a + b * b);
            float old_cx = cx;
            /* v184 (Lucas: caixa virando sozinha): o tombo
             * so avanca com o jogador em contato empurrando.
             * Soltou no meio (antes de ~75 graus), a caixa
             * freia e VOLTA p/ a face de partida em vez de
             * completar sozinha se afastando; so depois de
             * ~75 graus (praticamente deitada) ela assenta
             * na face seguinte. Teto angular menor (1,6
             * rad/s) p/ o centro nao correr mais que o
             * jogador empurrando (vao visivel no video). */
            if (g->crate_tip_contact > 0.0f &&
                g->input_axis * dir > 0.7f) {
                g->crate_ang_vel += dir * lv->gravity / diag *
                                    sinf(theta - atan2f(a, b)) * dt;
            } else if (theta < 1.31f) {
                float volta = -dir * (0.5f + 2.0f * theta);
                if (volta < -2.0f) volta = -2.0f;
                if (volta > 2.0f) volta = 2.0f;
                g->crate_ang_vel += (volta - g->crate_ang_vel) *
                                    (18.0f * dt > 1.0f ? 1.0f
                                                        : 18.0f * dt);
            } else {
                g->crate_ang_vel += dir * lv->gravity / diag *
                                    sinf(theta - atan2f(a, b)) * dt;
            }
            if (g->crate_ang_vel > 1.6f) g->crate_ang_vel = 1.6f;
            if (g->crate_ang_vel < -1.6f) g->crate_ang_vel = -1.6f;
            theta += g->crate_ang_vel * dir * dt;
            if (theta <= 0.0f ||
                (g->crate_tip_contact <= 0.0f && theta < 0.02f)) {
                theta = 0.0f;
                g->crate_tip_dir = 0;
                g->crate_ang_vel = 0.0f;
                g->crate_tip_cooldown = 0.25f; /* v166 */
            } else if (theta >= ((float)M_PI * 0.5f)) {
                theta = ((float)M_PI * 0.5f);
                g->crate_tip_dir = 0;
                g->crate_ang_vel = 0.0f;
                /* v176: 0,2 s (era 0,5); a carga de ~0,6 s ja
                 * impede tombo em cadeia, cooldown longo so
                 * fazia a caixa parecer travada empurrando. */
                g->crate_tip_cooldown = 0.2f;
                /* v182 (Lucas: "som de grito"): box_fall e o
                 * grito do inimigo caindo no abismo (box =
                 * inimigo no original: box_boom/box_helmet/
                 * box_grrr), nao som de caixa de madeira.
                 * Tombo da caixa nao toca mais esse som. */
            }
            cs = cosf(dir * theta); sn = sinf(dir * theta);
            cx = piv_x + ox * cs - oy * sn;
            cy = piv_y + ox * sn + oy * cs;
            g->crate_x = cx - a;
            g->crate_y = cy - b;
            g->crate_angle = base + dir * theta;
            while (g->crate_angle > (float)M_PI)
                g->crate_angle -= 2.0f * (float)M_PI;
            while (g->crate_angle < -(float)M_PI)
                g->crate_angle += 2.0f * (float)M_PI;
            g->crate_vx = dt > 0.0f ? (cx - old_cx) / dt : 0.0f;
            g->crate_vy = 0.0f;
            g->crate_grounded = 1;
            return;
        }
    }

    g->crate_vy += lv->gravity * dt;
    if (g->crate_vy > lv->terminal_velocity)
        g->crate_vy = lv->terminal_velocity;

    /* Horizontal: tenta mover; paredes/diagonais ingremes
     * bloqueiam (v165: sem prender caixa ja embutida). */
    if (g->crate_vx != 0.0f) {
        float old_x = g->crate_x;
        g->crate_x += g->crate_vx * dt;
        if (crate_wall_blocked(g, old_x, g->crate_x)) {
            g->crate_x = old_x;
            g->crate_vx = 0.0f;
        }
        /* Atrito com o chao: a caixa para quando ninguem empurra. */
        if (g->crate_grounded) {
            /* v191 (Lucas: caixas pesadas): atrito ao soltar
             * 900 -> 450 px/s2, escalado leve pela densidade
             * original (0,2 mais leve que 0,4). */
            float den_f = g->crate_density > 0.05f
                ? sqrtf(0.30f / g->crate_density) : 1.0f;
            float dec;
            if (den_f < 0.85f) den_f = 0.85f;
            if (den_f > 1.20f) den_f = 1.20f;
            dec = 450.0f / den_f * dt;
            if (g->crate_vx > dec) g->crate_vx -= dec;
            else if (g->crate_vx < -dec) g->crate_vx += dec;
            else g->crate_vx = 0.0f;
        }
    }

    /* Vertical: pousa na superficie sob a base. */
    prev_bottom = g->crate_y + lv->crate_h;
    g->crate_y += g->crate_vy * dt;
    bottom = g->crate_y + lv->crate_h;
    g->crate_grounded = 0;
    if (g->crate_vy >= 0.0f) {
        float xs[3];
        int k, found = 0;
        float best = 0.0f;
        xs[0] = g->crate_x + 4.0f;
        xs[1] = g->crate_x + lv->crate_w * 0.5f;
        xs[2] = g->crate_x + lv->crate_w - 4.0f;
        for (k = 0; k < 3; k++) {
            float y;
            /* v236 (fase 4 buraco): caixa empurrada sobre
             * a pedra desce a borda direita e a base ja
             * passava da superficie da borda -- ela caia
             * atraves do terreno e renascia no inicio.
             * Na regiao do buraco a busca de apoio sobe
             * ate 170 px p/ pousar na borda/chao direito. */
            float up = (lv->id == 4 && xs[k] > 4600.0f &&
                        xs[k] < 5050.0f) ? 170.0f : 6.0f;
            if (rb4_terrain_surface_y(g, xs[k], prev_bottom - up,
                                      bottom + 6.0f, &y)) {
                if (!found || y < best) { best = y; found = 1; }
            }
        }
        /* v49 (fase 4): a caixa tambem apoia na pedra grande
         * (empurrada sobre a pedra que tampou o fosso, vira
         * degrau do penhasco final, como no video). */
        for (i = 0; i < lv->special_count; i++) {
            Rb4Special *sp = &lv->specials[i];
            float cx = g->crate_x + lv->crate_w * 0.5f;
            float dx, top;
            if (sp->type == RB4_SPECIAL_PLANK) {
                /* v50 fase 4: caixa apoia na prancha da mesa;
                 * ao sair dela, a prancha cai (state 1). */
                float ex, ey, t;
                plank_free_end(sp, &ex, &ey);
                if (cx < ex || cx > sp->x) continue;
                t = (sp->x - cx) / (sp->x - ex > 1.0f ?
                                    sp->x - ex : 1.0f);
                top = sp->y + (ey - sp->y) * t;
                if (prev_bottom <= top + 18.0f &&
                    bottom >= top - 6.0f &&
                    (!found || top < best)) {
                    best = top; found = 1;
                }
                continue;
            }
            if (sp->type != RB4_SPECIAL_BOULDER) continue;
            dx = cx - sp->x;
            if (fabsf(dx) > sp->r + lv->crate_w * 0.35f) continue;
            top = sp->y - sqrtf(sp->r * sp->r -
                                (fabsf(dx) < sp->r ? dx * dx
                                                   : sp->r * sp->r));
            if (prev_bottom <= top + 18.0f && bottom >= top - 6.0f &&
                (!found || top < best)) {
                best = top; found = 1;
            }
        }
        /* v161D: caixa apoia em bodies (fase 4: box1 sobre a
         * wood1 afundava 299->322 em 10 s; update_crate so
         * via terreno/prancha/pedra/agua). Topo do poligono/
         * circulo na amostra do centro da caixa, com
         * filtro cat/mask da caixa (cat=1,mask=65535 em todas
         * as caixas do JSON) e a mesma tolerancia da prancha.
         * Sensor, porta aberta, botao e martelo nao sao
         * suporte. */
        {
            for (i = 0; i < lv->body_count; i++) {
                Rb4Body *b = &lv->bodies[i];
                int k;
                if (b->sensor) continue;
                if (b->kind == RB4_BODY_BUTTON ||
                    b->kind == RB4_BODY_HAMMER) continue;
                if (b->kind == RB4_BODY_DOOR &&
                    v71_door_open(g, b)) continue;
                if (strncmp(b->name, "hamPatch", 8) == 0)
                    continue;
                if (!filter_collide(g, 1, 65535,
                                    b->cat, b->mask))
                    continue;
                for (k = 1; k < 2; k++) { /* centro: quina
                    * de poste nao levanta a caixa (fase 4) */
                    float top = 0.0f;
                    int have = 0;
                    if (b->radius > 0.0f) {
                        float dx = xs[k] - b->x;
                        if (fabsf(dx) < b->radius) {
                            top = b->y - sqrtf(b->radius *
                                b->radius - dx * dx);
                            have = 1;
                        }
                    } else {
                        int pi, np = body_poly_total(g, b);
                        if (np == 0) {
                            /* sem poligono: retangulo w/h */
                            float hw = b->w * 0.5f;
                            if (xs[k] >= b->x - hw &&
                                xs[k] <= b->x + hw) {
                                top = b->y - b->h * 0.5f;
                                have = 1;
                            }
                        }
                        for (pi = 0; pi < np; pi++) {
                            int nv, j;
                            const float (*v)[2] =
                                body_poly_verts(g, b, pi, &nv);
                            for (j = 0; j < nv; j++) {
                                float x1, y1, x2, y2, y;
                                poly_world_vert(b, v, j,
                                                &x1, &y1);
                                poly_world_vert(b, v,
                                    (j + 1) % nv, &x2, &y2);
                                if (fabsf(x2 - x1) < 0.01f)
                                    continue;
                                if (fabsf(y2 - y1) >
                                    fabsf(x2 - x1) * 1.2f)
                                    continue; /* parede */
                                if (xs[k] < (x1 < x2 ? x1 : x2) ||
                                    xs[k] > (x1 > x2 ? x1 : x2))
                                    continue;
                                y = y1 + (y2 - y1) *
                                    (xs[k] - x1) / (x2 - x1);
                                if (!have || y < top) {
                                    top = y; have = 1;
                                }
                            }
                        }
                    }
                    if (have && prev_bottom <= top + 18.0f &&
                        bottom >= top - 6.0f &&
                        (!found || top < best)) {
                        best = top; found = 1;
                        sup_body = b;
                    }
                }
            }
            /* atrito: corpo que se move carrega a caixa */
            if (sup_body && sup_body->dynamic == 2)
                g->crate_x += (sup_body->x -
                               sup_body->prev_x) * 0.8f;
            /* v176 frente D (fase 4): caixa sobre prancha
             * inclinada desliza p/ baixo ate o chao (antes
             * ficava pendurada na rampa da mesinha tombada,
             * apoiada so pela amostra do centro). */
            if (sup_body && sup_body->dynamic == 2) {
                float dev = sup_body->angle -
                            sup_body->init_angle;
                while (dev > 180.0f) dev -= 360.0f;
                while (dev < -180.0f) dev += 360.0f;
                if (fabsf(dev) > 12.0f && fabsf(dev) < 80.0f) {
                    g->crate_vx += sinf(dev * (float)M_PI /
                                        180.0f) *
                                   /* v235: 1,6->1,0 e teto
                                    * 220->170, a caixa saia
                                    * lancada da prancha */
                                   lv->gravity * dt * 1.0f *
                                   g->gravity_dir;
                    if (g->crate_vx > 170.0f)
                        g->crate_vx = 170.0f;
                    if (g->crate_vx < -170.0f)
                        g->crate_vx = -170.0f;
                }
            }
        }
        /* v244 (Lucas foto 2026-12-27, caixa circulada em
         * cima da estrutura da fase 6): caixa apoiada em
         * OUTRA caixa nao contava como apoio aqui -- so a
         * colisao caixa-caixa assentava o y depois, mas no
         * update ela estava "no ar" e ganhava rotacao do
         * vx (ramo airborne abaixo): empurrada da estrutura
         * p/ cima da caixa dentro do carrinho, ela rolava
         * girando sobre a de baixo, saia do carrinho e
         * assentava de cabeca p/ baixo flutuando ao lado.
         * Topo da outra caixa sob o centro e apoio de
         * verdade, igual a body: grounded, angulo assenta
         * na face e o atrito segura. A propria caixa (a do
         * espelho) fica fora pela posicao. */
        for (i = 0; i < lv->crate_count; i++) {
            Rb4Crate *o = &lv->crates[i];
            float top = o->y;
            if (fabsf(o->x - g->crate_x) < 2.0f &&
                fabsf(o->y - g->crate_y) < 2.0f)
                continue; /* ela mesma */
            if (xs[1] < o->x || xs[1] > o->x + o->w)
                continue;
            if (prev_bottom <= top + 18.0f &&
                bottom >= top - 6.0f &&
                (!found || top < best)) {
                best = top; found = 1;
                sup_body = NULL;
            }
        }
        /* v166 (Lucas): caixa NAO tem colisao com a agua,
         * ela cai/afunda (sensor original e puro, sem
         * empuxo; o flutuar da v103 era invencao). Ao
         * cruzar a superficie caindo, bolinha triste. */
        for (i = 0; i < lv->sensor_count; i++) {
            Rb4Sensor *ws = &lv->sensors[i];
            if (ws->kind != RB4_SENSOR_WATER) continue;
            if (g->crate_x + lv->crate_w < ws->x ||
                g->crate_x > ws->x + ws->w) continue;
            if (!g->crate_water_sad_done &&
                prev_bottom < ws->y && bottom >= ws->y) {
                g->crate_water_sad_done = 1;
                g->sad_t = 1.2f;
                /* v226 (Lucas): som ao ficar triste
                 * (need_reset que ele mandou). */
                g->audio_events |= RB4_SFX_SAD;
            }
        }
        if (found) {
            support = best;
            /* v182: pouso forte da caixa tambem sem o
             * grito box_fall (ver tombo acima). */
            g->crate_y = support - lv->crate_h;
            g->crate_vy = 0.0f;
            g->crate_grounded = 1;
        }
    }
    /* v50: caixa tomba/gira como no original (sobre a pedra,
     * caindo da mesa); assenta reta no chao plano. */
    if (g->crate_grounded) {
        /* v165: assenta na face mais proxima (tombo de
         * 90 graus fica de lado, como no original); sobre
         * pedra/prancha o alvo continua o da v50. */
        float target = floorf(g->crate_angle / ((float)M_PI * 0.5f) +
                              0.5f) * ((float)M_PI * 0.5f);
        int j;
        for (j = 0; j < lv->special_count; j++) {
            Rb4Special *sp = &lv->specials[j];
            float cx = g->crate_x + lv->crate_w * 0.5f;
            if (sp->type == RB4_SPECIAL_BOULDER &&
                fabsf(cx - sp->x) < sp->r + lv->crate_w * 0.35f)
                target = clampf((cx - sp->x) / sp->r, -1.0f, 1.0f) *
                         0.45f;
            if (sp->type == RB4_SPECIAL_PLANK && sp->t > 0.05f &&
                cx > sp->x - sp->w && cx < sp->x)
                target = -0.35f * sp->t;
        }
        /* v235 (Lucas fase 4): caixa apoiada em body
         * inclinado (prancha da mesinha tombando) gira
         * junto com ele; antes o alvo era a face reta e
         * ela deslizava/caia plana, "parecendo um png",
         * enquanto a prancha girava 46 graus embaixo. */
        if (sup_body && sup_body->dynamic == 2) {
            float dev = sup_body->angle -
                        sup_body->init_angle;
            while (dev > 180.0f) dev -= 360.0f;
            while (dev < -180.0f) dev += 360.0f;
            if (fabsf(dev) > 3.0f && fabsf(dev) < 80.0f)
                target = floorf(g->crate_angle /
                                ((float)M_PI * 0.5f) + 0.5f) *
                             ((float)M_PI * 0.5f) +
                         dev * (float)M_PI / 180.0f;
        }
        g->crate_ang_vel += (30.0f * (target - g->crate_angle) -
                             8.0f * g->crate_ang_vel) * dt;
    } else {
        g->crate_ang_vel += g->crate_vx * dt * 0.004f;
        if (g->crate_ang_vel > 2.2f) g->crate_ang_vel = 2.2f;
        if (g->crate_ang_vel < -2.2f) g->crate_ang_vel = -2.2f;
    }
    g->crate_angle += g->crate_ang_vel * dt;
    while (g->crate_angle > (float)M_PI)
        g->crate_angle -= 2.0f * (float)M_PI;
    while (g->crate_angle < -(float)M_PI)
        g->crate_angle += 2.0f * (float)M_PI;
    if (g->crate_y > 1200.0f) { /* seguranca: volta ao inicio */
        g->crate_x = lv->crate_init_x;
        g->crate_y = lv->crate_init_y;
        g->crate_vx = g->crate_vy = 0.0f;
        g->crate_angle = g->crate_ang_vel = 0.0f;
        g->crate_tip_dir = 0;
    }
}

/* v166 (Lucas: "e so encostar a pontinha que ela ja
 * vira"): tombo exige empurrao sustentado de verdade.
 * Carga acumula no contato (collide, 4 subpassos) e
 * decai em update_crate; raspao/toque leve nunca tomba.
 * Ao tombar, velocidade angular logo acima da critica
 * (empurrao fraco volta, sustentado completa). */

/* v194 (Lucas: caixas virando sozinhas; devem virar apenas
 * com bifurcacao/desnivel, nao no plano): amostra a
 * superficie sob a base e logo a frente. Plano (tudo no
 * mesmo nivel) nao acumula carga de tombo -- so desliza. */
static int crate_support_uneven(Rb4Game *g, int dir)
{
    Rb4Level *lv = &g->level;
    float bottom = g->crate_y + lv->crate_h;
    float lead = dir > 0 ? g->crate_x + lv->crate_w : g->crate_x;
    float trail = dir > 0 ? g->crate_x : g->crate_x + lv->crate_w;
    float xs[4], surf[4];
    int have[4], k;
    xs[0] = trail + (dir > 0 ? 6.0f : -6.0f);
    xs[1] = g->crate_x + lv->crate_w * 0.5f;
    xs[2] = lead - (dir > 0 ? 6.0f : -6.0f);
    xs[3] = lead + dir * 22.0f;
    for (k = 0; k < 4; k++)
        have[k] = rb4_terrain_surface_y(g, xs[k], bottom - 64.0f,
                                        bottom + 64.0f, &surf[k]);
    if (!have[1]) return 1; /* apoio em body: preserva fase 4 */
    for (k = 0; k < 4; k++)
        if (!have[k]) return 1; /* borda/vazio */
    if (fabsf(surf[2] - surf[0]) > 10.0f) return 1;
    if (surf[3] > bottom + 10.0f) return 1; /* queda a frente */
    if (surf[3] < bottom - 10.0f) return 1; /* degrau subivel */
    return 0; /* plano */
}
static int crate_try_tip(Rb4Game *g, int dir)
{
    Rb4Level *lv = &g->level;
    if (!g->crate_grounded || g->crate_tip_dir != 0 ||
        g->crate_tip_cooldown > 0.0f) return 0;
    if (!crate_support_uneven(g, dir)) return 0; /* v194 */
    /* v191: caixa mais leve desliza mais rapido e o contato
     * por subpasso cai; carga 0,25 -> 0,28 mantem o tombo
     * apos ~0,6 s de empurrao sustentado (v184). */
    g->crate_tip_charge += RB4_FIXED_DT * 0.32f;
    if (g->crate_tip_charge < 0.55f) return 0; /* v185: desliza antes */
    if (crate_wall_blocked(g, g->crate_x,
                           g->crate_x + dir * lv->crate_w * 0.5f)) {
        g->crate_tip_charge = 0.0f;
        return 0;
    }
    g->crate_tip_charge = 0.0f;
    g->crate_tip_dir = dir;
    g->crate_tip_base = floorf(g->crate_angle /
        ((float)M_PI * 0.5f) + 0.5f) * ((float)M_PI * 0.5f);
    g->crate_angle = g->crate_tip_base;
    /* v176 frente A: 3,4 rad/s fixo nao vencia a barreira de
     * gravidade da caixa quadrada (critico 3,64 rad/s com
     * g=1800, diag=79,5: tombava ate 26 graus e voltava --
     * outra metade do "nao vira mais").
     * v183 (Lucas: "a caixa ainda esta virando de lado
     * sozinha"): a v176 punha w0 = 1,3x a critica, ou
     * seja, disparado o tombo ele completava sozinho e
     * se afastava do jogador mesmo soltando. Agora w0 =
     * 0,85x a critica (ABAIXO da barreira): quem completa
     * o tombo e o torque do empurrao em contato
     * (crate_push_torque); soltando antes do equilibrio
     * (~45 graus) a caixa volta e assenta na face de
     * partida, soltando depois ela completa uma vez e
     * para (cooldown + carga nova p/ tombar de novo).
     * w_crit = sqrt(2*g/diag*(1-cos(atan2(a,b)))). */
    {
        float a = lv->crate_w * 0.5f, b = lv->crate_h * 0.5f;
        float diag = sqrtf(a * a + b * b);
        float wcrit = sqrtf(2.0f * lv->gravity / diag *
                            (1.0f - cosf(atan2f(a, b))));
        /* v184: arranque menor; quem completa e o contato */
        g->crate_ang_vel = dir * 0.55f * wcrit;
        g->crate_tip_contact = 0.08f;
    }
    return 1;
}

/* v183: torque do empurrao sustentado durante o tombo.
 * Chamado nos contatos (adjacencia, lado, quina da tampa)
 * com o jogador no chao empurrando na direcao do tombo.
 * Aceleracao de 6 rad/s^2 vence a barreira que falta
 * (w0 = 0,85x critica) e o teto de 3,2 rad/s em contato
 * impede a caixa de disparar p/ longe do jogador
 * (antes: pico ~8,6 rad/s, vao de ~20 px no video). */
static void crate_push_torque(Rb4Game *g, int dir)
{
    if (g->crate_tip_dir != dir || !g->grounded) return;
    if (g->input_axis * (float)dir <= 0.7f) return;
    /* v184: renova o contato que autoriza o tombo a
     * avancar; teto 1,6 rad/s (centro nao foge do jogador). */
    g->crate_tip_contact = 0.08f;
    /* torque forte o bastante p/ vencer a barreira da
     * gravidade (~16 rad/s^2 no inicio) sem arranque:
     * sem contato, nenhum torque e a caixa volta. */
    g->crate_ang_vel += (float)dir * 19.0f *
                        RB4_FIXED_DT * 0.25f;
    if ((float)dir * g->crate_ang_vel > 1.6f)
        g->crate_ang_vel = (float)dir * 1.6f;
}

/* Circulo do jogador contra a caixa orientada (v165: a
 * caixa tomba sobre as quinas, colisao acompanha o angulo),
 * com empurrao de qualquer lado. */
static void collide_player_crate(Rb4Game *g)
{
    Rb4Level *lv = &g->level;
    float r, ccx, ccy, dx, dy, cs, sn, lx, ly, clx, cly;
    float wx, wy, dist2, cdx, cdy;
    if (!lv->has_crate) return;
    r = lv->player_radius;
    ccx = g->crate_x + lv->crate_w * 0.5f;
    ccy = g->crate_y + lv->crate_h * 0.5f;
    dx = g->px - ccx; dy = g->py - ccy;
    cdx = dx; cdy = dy; /* centro->jogador, mundo (v176) */
    cs = cosf(g->crate_angle); sn = sinf(g->crate_angle);
    lx = dx * cs + dy * sn;
    ly = -dx * sn + dy * cs;
    clx = clampf(lx, -lv->crate_w * 0.5f, lv->crate_w * 0.5f);
    cly = clampf(ly, -lv->crate_h * 0.5f, lv->crate_h * 0.5f);
    wx = ccx + clx * cs - cly * sn;
    wy = ccy + clx * sn + cly * cs;
    dx = g->px - wx; dy = g->py - wy;
    dist2 = dx * dx + dy * dy;
    if (dist2 >= r * r) {
        /* v176 frente A: empurrando deslizando, jogador e
         * caixa andam a mesma velocidade (175 px/s) com folga
         * de ~0,1 px -- nao ha penetracao nos subpassos e a
         * carga de tombo nunca acumulava (medido: charge
         * travado em 0,008 empurrando 6 s). Adjacencia lateral
         * (centro ao lado da face, a <6 px) segurando na
         * direcao da caixa conta como empurrao sustentado;
         * toque leve nao junta os ~0,6 s de carga. */
        float dir = cdx < 0.0f ? 1.0f : -1.0f;
        if (dist2 < (r + 6.0f) * (r + 6.0f) &&
            fabsf(cdx) > lv->crate_w * 0.5f - 2.0f &&
            fabsf(cdy) < lv->crate_h * 0.5f &&
            g->grounded && /* v182: caindo ao lado nao carrega tombo */
            g->input_axis * dir > 0.7f) {
            crate_push_torque(g, dir > 0.0f ? 1 : -1);
            crate_try_tip(g, dir > 0.0f ? 1 : -1);
        }
        return;
    }

    if (dist2 < 0.0001f) {
        /* Centro dentro da caixa: sai pelo topo. */
        g->py = g->crate_y - r;
        if (g->vy > 0.0f) g->vy = 0.0f;
        g->grounded = 1;
        return;
    }
    {
        float dist = sqrtf(dist2);
        float nx = dx / dist;
        float ny = dy / dist;
        float push = r - dist;
        /* v176 frente A: classificar pela normal do MUNDO
         * (nx,ny), nao a local: com a caixa tombada a 90
         * graus os eixos locais trocam e empurrar de lado
         * caia no ramo "teto" -- caixa assentada de lado nao
         * empurrava mais (jogador correndo no lugar a
         * 656 px/s contra ela, medido). */
        if (ny < -0.6f ||
            (ny < -0.30f && g->prev_py + r < g->crate_y + 6.0f)) {
            /* Em cima da caixa (inclusive na quina). */
            g->px += nx * push;
            g->py += ny * push;
            if (g->vy > 0.0f) g->vy = 0.0f;
            g->grounded = 1;
            /* v165: em cima da quina empurrando para o outro
             * lado, a caixa tomba sobre a quina oposta
             * (mexer de qualquer lado, foto do Lucas com a
             * caixa encostada no barranco). */
            /* v166: andar sobre a tampa nao tomba; so
             * empurrao forte sustentado na quina. */
            if (fabsf(g->input_axis) > 0.8f &&
                fabsf(cdx) > lv->crate_w * 0.32f &&
                g->input_axis * cdx < 0.0f) {
                crate_push_torque(g,
                    g->input_axis > 0.0f ? 1 : -1);
                crate_try_tip(g, g->input_axis > 0.0f ? 1 : -1);
            }
            if (g->crate_tip_dir != 0)
                g->px += g->crate_vx * RB4_FIXED_DT * 0.25f;
        } else if (fabsf(nx) > 0.6f && fabsf(ny) < 0.8f) {
            /* Empurrando de lado: a caixa cede, o jogador
             * acompanha. Empurrao na parte alta tomba a
             * caixa sobre a quina (v165); na parte baixa
             * desliza como antes. */
            float dir = nx > 0.0f ? -1.0f : 1.0f;
            float old_crate_x = g->crate_x;
            int blocked;
            /* v166: empurrao forte sustentado (~0,6 s de
             * carga); raspao diagonal de quina so desliza.
             * v176 (Lucas: caixa nao vira mais, so vai p/
             * frente e p/ tras): a v166 exigia contato alto
             * (cly < -0,35h), inalcancavel empurrando do chao
             * -- centro da bola fica em cly=+24 numa caixa de
             * 112,5 (gate pedia < -39), carga ficava 0 para
             * sempre. Empurrando de verdade do chao ela tomba
             * como no original; toque leve (<~0,3 s) nao junta
             * carga e so desliza. */
            /* v183: caindo contra a lateral tambem nao
             * carrega tombo (a v182 so fechou a adjacencia);
             * empurrando no chao, o torque mantem o tombo
             * em contato. */
            if (g->grounded &&
                !(fabsf(nx) > 0.45f && fabsf(ny) > 0.45f) &&
                g->input_axis * dir > 0.7f)
                crate_push_torque(g, dir > 0.0f ? 1 : -1);
            if (g->grounded &&
                !(fabsf(nx) > 0.45f && fabsf(ny) > 0.45f) &&
                g->input_axis * dir > 0.7f &&
                crate_try_tip(g, dir > 0.0f ? 1 : -1)) {
                g->px += nx * push * 0.25f;
                return;
            }
            g->crate_x += dir * push;
            blocked = crate_wall_blocked(g, old_crate_x,
                                         g->crate_x) ||
                      /* v178 (frente B 1): encostada na
                       * ladeira/parede, a caixa nao anda mas
                       * o servo abaixo mantinha vx=85 para
                       * sempre (posicao congelada). Sonda de
                       * 4 px na direcao do empurrao: bloqueada
                       * = sem velocidade fantasma. */
                      crate_wall_blocked(g, g->crate_x,
                                         g->crate_x + dir * 4.0f);
            if (blocked) {
                /* v236 (Lucas fase 4: caixa presa no
                 * buraco sobre a pedra): borda baixa do
                 * buraco e degrau p/ a caixa empurrada,
                 * como no fisico original -- ela sobe a
                 * borda (ate 24 px) em vez de travar na
                 * quina. Parede alta continua bloqueando
                 * (altura restaurada). */
                float lift, y0 = g->crate_y;
                for (lift = 6.0f; lift <= 48.0f; lift += 6.0f) {
                    g->crate_y = y0 - lift;
                    if (!crate_wall_blocked(g, old_crate_x,
                                            g->crate_x) &&
                        !crate_wall_blocked(g, g->crate_x,
                                            g->crate_x +
                                                dir * 4.0f)) {
                        blocked = 0;
                        break;
                    }
                }
                if (blocked) g->crate_y = y0;
            }
            if (blocked) {
                g->crate_x = old_crate_x;
                g->crate_vx = 0.0f;
                g->px += nx * push;
                if ((dir > 0.0f && g->vx > 0.0f) ||
                    (dir < 0.0f && g->vx < 0.0f))
                    g->vx = 0.0f;
            } else {
                /* v191 (Lucas: caixas mais leves/facies): servo
                 * de deslize 150 -> 185 px/s (minimo 85 -> 110;
                 * 210-240 da auditoria passava do ponto: caixa
                 * chegava ao degrau/fosso antes de tombar e
                 * quebrava v176/v183-186), escalado leve pela
                 * densidade original e respondendo ao analogico
                 * (toque parcial empurra parcial). Desliza reta
                 * primeiro, tomba so empurrando em contato. */
                float den_f = g->crate_density > 0.05f
                    ? sqrtf(0.30f / g->crate_density) : 1.0f;
                float cap, minimo, eff, want;
                if (den_f < 0.85f) den_f = 0.85f;
                /* v194 (Lucas: essa caixa 12% mais leve):
                 * box1 da fase 6 (densidade 0,2 -> 0,176 no
                 * dado) saturava o clamp e o pedido era
                 * inerte; teto 1,066 so nela (+6,6% de servo
                 * pela lei sqrt: -12% de massa). */
                {
                    float den_cap = (g->level.id == 6 &&
                        g->level.crate_init_x > 1700.0f &&
                        g->level.crate_init_x < 1850.0f)
                        ? 1.066f : 1.0f;
                    if (den_f > den_cap) den_f = den_cap;
                }
                cap = 185.0f * den_f;
                minimo = 110.0f * den_f;
                eff = (fabsf(g->input_axis) - 0.30f) / 0.70f;
                if (eff < 0.0f) eff = 0.0f;
                if (eff > 1.0f) eff = 1.0f;
                eff *= eff; /* parcial empurra bem parcial */
                want = dir * (minimo + (cap - minimo) * eff);
                g->crate_vx = want;
                if ((dir > 0.0f && g->vx > fabsf(want) + 20.0f) ||
                    (dir < 0.0f && g->vx < -fabsf(want) - 20.0f))
                    g->vx = dir * (fabsf(want) + 20.0f);
                g->px += nx * push * 0.25f;
            }
        } else {
            g->px += nx * push;
            g->py += ny * push;
            if (ny > 0.6f && g->vy < 0.0f) g->vy = 0.0f; /* teto */
        }
    }
}


/* ------------------------------------------------------------------ */
/* Entidades v10: inimigos, molas, checkpoints, plataformas moveis,   */
/* esteiras, perigos, portoes/botoes e chefes                         */
/* ------------------------------------------------------------------ */

static float pingpong01(float t)
{
    float f = t - floorf(t);
    return f < 0.5f ? f * 2.0f : 2.0f - f * 2.0f;
}

/* v100: seletor abre na fase atual/proxima, nao em mundo 1. */
static void selector_sync_to_level(Rb4Game *g, int level)
{
    if (level < 1) level = 1;
    if (level > RB4_LEVEL_COUNT) level = RB4_LEVEL_COUNT;
    g->selector_world = (level - 1) / RB4_LEVELS_PER_WORLD;
    g->selector_cursor = (level - 1) % RB4_LEVELS_PER_WORLD;
}

/* v161D: achId original (estrela/inimigo ach). O original
 * concede conquista (Game::giveAchievement/unlockAchievement
 * no .so); aqui registra+persisti, SEM popup/som/bola nova
 * (elemento nao pedido/decidido). IDs reais: 1-7,22,30,31,34. */
static void grant_achievement(Rb4Game *g, int ach_id)
{
    unsigned long long bit;
#if RB4_TESTE_TUDO_LIBERADO
    /* v167: variante testes nao registra conquista nem no
     * estado em memoria (antes so suprimia save_dirty e um
     * save posterior, ex. trocar idioma, gravava o bit no
     * save da normal). Mesmo padrao de medalha/desbloqueio. */
    (void)g; (void)ach_id;
    return;
#endif
    if (ach_id <= 0 || ach_id >= 64) return;
    bit = 1ULL << ach_id;
    if (g->achievements & bit) return;
    g->achievements |= bit;
    g->save_dirty = 1;
    g->settings_version++;
}

/* v102: pontos da medalha contam acertos no chefe (60/75
 * tinham total 0 e nunca medalha; 45 enchia com a bomba).
 * Bomba do chefe 45 e arma, nao ponto. Chaves da 75 contam. */
static void medal_points(Rb4Game *g, int *pts, int *total)
{
    int i, inimigos = 0;
    for (i = 0; i < g->level.enemy_count; i++)
        if (enemy_counts_for_medal(g, &g->level.enemies[i]))
            inimigos++;
    *pts = g->stars + g->enemies_defeated;
    *total = g->stars_total + inimigos;
    if (g->level.boss.present && g->level.boss.max_hp > 0) {
        /* v129 (video m3): chefe 45 tem HP 6 (3 prensas + 3
         * bombas), mas a barra de medalha so avanca nos 3
         * acertos finais de bomba. */
        int boss_total = g->level.id == 45 ? 3
                                            : g->level.boss.max_hp;
        int hits = g->level.id == 45
                       ? 3 - g->level.boss.hp
                       : g->level.boss.max_hp - g->level.boss.hp;
        if (hits < 0) hits = 0;
        if (hits > boss_total) hits = boss_total;
        *pts += hits;
        *total += boss_total;
    }
    if (g->level.id == 75) {
        /* v136: total ja conta as 3 chaves do resgate desde a
         * luta (antes HUD dourava e caia p/ prata no resgate). */
        *pts += g->boss_keys_have;
        *total += 3;
    }
    if (*pts > *total) *pts = *total;
}

static void finish_level(Rb4Game *g)
{
    /* v99: guarda antes de emitir; MEDAL e WIN sao o mesmo
     * get_medal, emitir os dois dobrava o volume. */
    /* v136: empate game over x vitoria no mesmo passo: game
     * over nao vira vitoria/medalha/desbloqueio. */
    if (g->state == RB4_STATE_FIM ||
        g->state == RB4_STATE_GAMEOVER) return;
    g->state = RB4_STATE_FIM;
    g->flag_anim = 0.0f;
    g->transition_stage = 0;
    g->transition_wait = 0;
    g->transition_black_t = 0.0f;
    g->transition_reveal_t = 0.0f;
    g->level_title_t = 0.0f;
    /* v204: MEDAL (get_medal) no trigger real do fim de
     * fase, junto do WIN; mixer coalesce numa voz so
     * (v99: sem dobrar). Sozinho, MEDAL tocaria normal. */
    g->audio_events |= RB4_SFX_WIN | RB4_SFX_MEDAL;
    {
        int pts, total;
        medal_points(g, &pts, &total);
        g->last_medal = rb4_medal_for(pts, total);
    }
#if !RB4_TESTE_TUDO_LIBERADO
    /* v112: testes nao toca no save (medalha idem). */
    if (g->current_level >= 1 && g->current_level <= RB4_LEVEL_COUNT &&
        g->last_medal > g->medals[g->current_level - 1])
        g->medals[g->current_level - 1] = (unsigned char)g->last_medal;
    /* v100: save da versao de testes nao libera a normal. */
    if (g->current_level >= g->unlocked_levels &&
        g->unlocked_levels < RB4_LEVEL_COUNT)
        g->unlocked_levels = g->current_level + 1;
    g->save_dirty = 1;
    g->settings_version++;
#endif
}

/* Dano: perde coracao, empurrao e invulnerabilidade breve. */
static void damage_player(Rb4Game *g, float knock_dir)
{
    /* v204 (auditoria v203, prensas 37/39/42/45): morte
     * instantanea ja disparada neste passo (death_t>0, anjo
     * em curso) nao aceita dano comum depois dela no mesmo
     * passo -- era o 2o coracao no mesmo frame, pulando
     * anjo/respawn direto p/ game over. */
    if (g->death_t > 0.0f) return;
    if (g->invuln_t > 0.0f || g->state != RB4_STATE_JOGANDO) return;
    g->lives--;
    g->audio_events |= RB4_SFX_DAMAGE;
    g->invuln_t = 1.5f; /* invencibilidade intocada (v165) */
    /* v81/v165: marca do dano; o visual (piscar + cara de
     * dor) dura so 0,1 s (Lucas no console: "aparecendo por
     * muito tempo, deixe apenas por 0,1 segundos") -- ver
     * draw_player_item, hurt_blink_t > 1,40. */
    g->hurt_blink_t = 1.5f;
    g->vx = knock_dir * 300.0f;
    g->vy = -340.0f * g->gravity_dir;
    g->grounded = 0;
    if (g->lives <= 0) {
        g->lives = 0;
        g->audio_events |= RB4_SFX_ANGEL;
        g->state = RB4_STATE_GAMEOVER;
    }
}

static int circle_rect_overlap(float px, float py, float r,
                               float rx, float ry, float rw, float rh)
{
    float cx = clampf(px, rx, rx + rw);
    float cy = clampf(py, ry, ry + rh);
    float dx = px - cx, dy = py - cy;
    return dx * dx + dy * dy < r * r;
}

static void update_moving(Rb4Game *g, float dt)
{
    int i;
    (void)dt;
    for (i = 0; i < g->level.moving_count; i++) {
        Rb4Moving *m = &g->level.moving[i];
        float t = m->period > 0.1f
                      ? pingpong01(g->level_t / m->period + m->phase)
                      : 0.0f;
        m->prev_x = m->x;
        m->prev_y = m->y;
        m->x = m->init_x + m->dx * t;
        m->y = m->init_y + m->dy * t;
    }
    /* Carrega o jogador junto com a plataforma onde esta. */
    if (g->standing_moving >= 0 &&
        g->standing_moving < g->level.moving_count) {
        Rb4Moving *m = &g->level.moving[g->standing_moving];
        g->px += m->x - m->prev_x;
        g->py += m->y - m->prev_y;
    }
}

static void collide_moving_gates(Rb4Game *g)
{
    Rb4Level *lv = &g->level;
    float r = lv->player_radius;
    int i;
    g->standing_moving = -1;
    for (i = 0; i < lv->moving_count; i++) {
        Rb4Moving *m = &lv->moving[i];
        float top = m->y - m->h * 0.5f;
        if (g->px > m->x - m->w * 0.5f - r * 0.4f &&
            g->px < m->x + m->w * 0.5f + r * 0.4f &&
            g->vy >= -60.0f &&
            g->py + r > top - 14.0f && g->py + r < top + 30.0f) {
            g->py = top - r;
            if (g->vy > 0.0f) g->vy = 0.0f;
            g->grounded = 1;
            g->standing_moving = i;
        }
    }
    for (i = 0; i < lv->gate_count; i++) {
        Rb4Gate *gt = &lv->gates[i];
        float h;
        if (gt->open_anim >= 0.98f) continue;
        h = gt->h * (1.0f - gt->open_anim);
        if (!circle_rect_overlap(g->px, g->py, r, gt->x, gt->y + gt->h - h,
                                 gt->w, h))
            continue;
        /* Empurra para o lado mais proximo (ou topo). */
        if (g->py + r < gt->y + gt->h - h + 26.0f && g->vy >= 0.0f) {
            g->py = gt->y + gt->h - h - r;
            g->vy = 0.0f;
            g->grounded = 1;
        } else if (g->px < gt->x + gt->w * 0.5f) {
            g->px = gt->x - r;
            if (g->vx > 0.0f) g->vx = 0.0f;
        } else {
            g->px = gt->x + gt->w + r;
            if (g->vx < 0.0f) g->vx = 0.0f;
        }
    }
}

/* Chao sob o inimigo: superficie de terreno mais perto da altura
 * esperada (init), para o quadrado rolando acompanhar ladeira sem
 * flutuar nem enterrar, sem pular para uma plataforma acima. */
/* v168: amostragem de segmento do chao do inimigo num x.
 * Fase 51: roll1 (w=53) tombava p/ o centro exato de um vao
 * de 3 px entre balks (358-361), a amostragem pontual no
 * centro nao achava o balk superior, o fallback descia p/ o
 * inferior e depois ele subia atravessando a plataforma.
 * Corpo fisico ponteia o vao: amostrar tambem x+-w/4. */
static void enemy_ground_sample(Rb4Game *g, const Rb4Enemy *e,
                                float sx, float ref,
                                float *best, float *best_d,
                                float *fallback)
{
    int i;
    for (i = 0; i < g->level.segment_count; i++) {
        Rb4Segment eff;
        float lo, hi, y, d;
        const Rb4Segment *raw = &g->level.segments[i];
        /* v128: rejeita por bbox antes de copiar o segmento
         * (fase 51 tem 1024; chamado por inimigo/frame). */
        if (sx < raw->minx || sx > raw->maxx)
            continue;
        effective_segment(g, raw, &eff);
        if (g->level.schema_version >= 73 &&
            !filter_collide(g, 1, 65535, eff.cat, eff.mask))
            continue;
        lo = eff.x1 < eff.x2 ? eff.x1 : eff.x2;
        hi = eff.x1 < eff.x2 ? eff.x2 : eff.x1;
        if (hi - lo < 8.0f || sx < lo || sx > hi) continue;
        y = eff.y1 + (eff.y2 - eff.y1) *
            ((sx - eff.x1) / (eff.x2 - eff.x1));
        if (g->level.schema_version >= 73 && y < e->y - 4.0f)
            continue; /* v104: face inferior nao e chao (48) */
        d = fabsf(y - ref);
        if (d < *best_d) { *best_d = d; *best = y; }
        /* v166 (Lucas fase 9: inimigo flutuando): spawn
         * sobre a caixa ancorava ref no topo dela e o
         * chao real (113 px abaixo) era rejeitado pelo
         * limite de 90: patrulha inteira no ar. */
        if (y > ref && y < ref + 400.0f &&
            (*fallback == 0.0f || y < *fallback))
            *fallback = y;
    }
}
static float enemy_ground_y(Rb4Game *g, const Rb4Enemy *e)
{
    float ref = e->init_y + e->h * 0.5f;
    float best = ref, best_d = 90.0f;
    float fallback = 0.0f; /* v166: chao abaixo de ref */
    int i;
    enemy_ground_sample(g, e, e->x, ref, &best, &best_d,
                        &fallback);
    /* v168: centro sem chao na faixa (vao estreito sob o
     * centro): amostras da faixa do corpo antes do fallback
     * p/ o andar de baixo. Com chao no centro, nada muda. */
    if (best_d >= 90.0f) {
        enemy_ground_sample(g, e, e->x - e->w * 0.25f, ref,
                            &best, &best_d, &fallback);
        enemy_ground_sample(g, e, e->x + e->w * 0.25f, ref,
                            &best, &best_d, &fallback);
    }
    /* v166: topo de caixa e apoio de verdade */
    for (i = 0; i < g->level.crate_count; i++) {
        Rb4Crate *c = &g->level.crates[i];
        if (e->x >= c->x && e->x <= c->x + c->w &&
            fabsf(c->y - ref) < 90.0f)
            return c->y;
    }
    /* v103: inimigo estatico sobre corpo dinamico acompanha
     * o corpo (fase 24 flutuava 40px sobre gapPlat).
     * v167: corpo estatico solido e porta fechada tambem sao
     * apoio (fase 13: staticBox1 nasce sobre box2 estatica e
     * caia 185px na agua, ouro impossivel; 67/74: booms
     * nascem sobre porta horizontal fechada e caiam atraves
     * dela). Topo/faixa reais dos vertices: a porta deitada
     * tem verts assimetricos (topo = b->y, nao b->y-hh) e
     * body_half errava o apoio por 18px. Porta aberta nao
     * apoia (o boom cai p/ o chao pelo fallback). */
    for (i = 0; i < g->level.body_count; i++) {
        Rb4Body *b = &g->level.bodies[i];
        float top, d, minx, maxx;
        /* v169: swing/bridge/board/wood/plane/hide/move tambem
         * apoiam (fase 10: inimigos dos swings patrulhavam
         * atravessando a prancha inclinada, fundo constante
         * 118 px abaixo do topo na ponta direita). */
        int dinamico_apoio = b->dynamic == 2 &&
            (strncmp(b->name, "gapPlat", 7) == 0 ||
             strncmp(b->name, "plank", 5) == 0 ||
             strncmp(b->name, "cabine", 6) == 0 ||
             strncmp(b->name, "plat", 4) == 0 ||
             strncmp(b->name, "swing", 5) == 0 ||
             strncmp(b->name, "bridge", 6) == 0 ||
             strncmp(b->name, "board", 5) == 0 ||
             strncmp(b->name, "wood", 4) == 0 ||
             strncmp(b->name, "plane", 5) == 0 ||
             strncmp(b->name, "hide", 4) == 0 ||
             strncmp(b->name, "move", 4) == 0 ||
             strcmp(b->name, "lift") == 0);
        int estatico_apoio = b->dynamic == 0 &&
            b->kind != RB4_BODY_BUTTON &&
            b->kind != RB4_BODY_DOOR &&
            strncmp(b->name, "hamPatch", 8) != 0;
        int porta_apoio = b->kind == RB4_BODY_DOOR &&
            !v71_door_open(g, b);
        if (b->sensor || (!dinamico_apoio && !estatico_apoio &&
                          !porta_apoio)) continue;
        if (b->radius > 0.0f) {
            minx = b->x - b->radius; maxx = b->x + b->radius;
            top = b->y - b->radius * g->gravity_dir;
        } else {
            int pi, np = body_poly_total(g, b);
            minx = 1e18f; maxx = -1e18f;
            top = g->gravity_dir > 0.0f ? 1e18f : -1e18f;
            for (pi = 0; pi < np; pi++) {
                int nv, vi;
                const float (*v)[2] = body_poly_verts(g, b, pi, &nv);
                for (vi = 0; vi < nv; vi++) {
                    float wx, wy, wx2, wy2;
                    poly_world_vert(b, v, vi, &wx, &wy);
                    if (wx < minx) minx = wx;
                    if (wx > maxx) maxx = wx;
                    /* v169: topo NA VERTICAL do inimigo
                     * (interpola a aresta em e->x), nao o
                     * vertice mais alto do corpo inteiro --
                     * prancha inclinada de 567 px a 15 graus
                     * tem 148 px de desnivel entre pontas. */
                    poly_world_vert(b, v, (vi + 1) % nv, &wx2, &wy2);
                    if ((e->x >= wx && e->x <= wx2) ||
                        (e->x >= wx2 && e->x <= wx)) {
                        float t = wx2 != wx
                            ? (e->x - wx) / (wx2 - wx) : 0.0f;
                        float wyx = wy + (wy2 - wy) * t;
                        if (g->gravity_dir > 0.0f ? wyx < top
                                                  : wyx > top)
                            top = wyx;
                    }
                }
            }
            if (minx > maxx) continue;
            if (top > 1e17f || top < -1e17f) continue;
        }
        if (e->x < minx || e->x > maxx) continue;
        d = fabsf(top - ref);
        /* v169: swing inclinado -- o topo na vertical do
         * inimigo dista ate ~118 px do ref do spawn (ponta
         * direita da fase 10); o limite de 90 rejeitava o
         * apoio justamente onde ele enterrava. */
        if (d < (strncmp(b->name, "swing", 5) == 0
                     ? 170.0f : 90.0f)) return top;
    }
    if (best_d >= 90.0f && fallback > 0.0f) return fallback;
    return best;
}

/* v38: colisao do quadrado com caixa/pedra. Empurrado junto;
 * prensado contra parede/chao/teto sem espaco, esmagado. */
/* v226 (Lucas fotos 2026-12-25): inimigo sem colisao com
 * o carrinho/martelo/caixa -- square_blocked/boom_blocked
 * so olhavam o terreno. Corpo solido (bbox dos vertices
 * girados) e caixa bloqueiam a patrulha/perseguicao, com
 * a mesma excecao de degrau (topo perto do fundo = esta
 * apoiado em cima, nao bloqueia). Sensor, porta, botao e
 * disco (radius) nao bloqueiam. */
static int enemy_blocked_by_bodies(Rb4Game *g, Rb4Enemy *e,
                                   float nx)
{
    int i, j;
    float half = e->w * 0.5f, hh = e->h * 0.5f;
    for (i = 0; i < g->level.body_count; i++) {
        Rb4Body *b = &g->level.bodies[i];
        float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
        int pi, np;
        if (b->sensor || b->radius > 0.0f ||
            b->kind == RB4_BODY_DOOR ||
            b->kind == RB4_BODY_BUTTON || b->no_draw)
            continue;
        if (strncmp(b->name, "hamPatch", 8) == 0 ||
            strncmp(b->name, "link", 4) == 0)
            continue;
        /* v226: so carrinho/cargo/martelo (pedido do
         * Lucas); inimigo contra os outros corpos segue
         * como antes (regressoes swing/botao). */
        if (strcmp(b->name, "plane1") != 0 &&
            strncmp(b->name, "cargo", 5) != 0 &&
            strncmp(b->name, "cart", 4) != 0 &&
            b->kind != RB4_BODY_HAMMER)
            continue;
        /* v226 perf (Lucas: jogo travando no console):
         * rejeita corpo longe antes de montar bbox dos
         * poligonos (body_poly_total varre todos os
         * body_polys; sem isto era O(corpos x polys) por
         * inimigo por passo). */
        if (fabsf(b->x - nx) > b->w + 320.0f ||
            fabsf(b->y - e->y) > b->h + 320.0f)
            continue;
        /* v226: o poligono do plane1 (carrinho 4/12) e so
         * a prancha do topo; paredes/piso do U sao caixas
         * sinteticas (inimigo atravessava o carrinho). */
        if (strcmp(b->name, "plane1") == 0 && b->w > 120.0f &&
            b->h > 120.0f) {
            minx = b->x; maxx = b->x + b->w;
            miny = b->y; maxy = b->y + 170.0f;
        } else {
            np = body_poly_total(g, b);
            for (pi = 0; pi < np; pi++) {
                int nv;
                const float (*v)[2] =
                    body_poly_verts(g, b, pi, &nv);
                for (j = 0; j < nv; j++) {
                    float wx, wy;
                    poly_world_vert(b, v, j, &wx, &wy);
                    if (wx < minx) minx = wx;
                    if (wx > maxx) maxx = wx;
                    if (wy < miny) miny = wy;
                    if (wy > maxy) maxy = wy;
                }
            }
            if (maxx < -1e8f) continue;
        }
        if (maxx < nx - half + 1.0f || minx > nx + half - 1.0f)
            continue;
        if (miny > e->y + hh - 20.0f || maxy < e->y)
            continue; /* degrau/apoiado em cima ou por baixo */
        if (maxy > e->y - hh + 1.0f && miny < e->y + hh - 1.0f) {
            /* ja sobreposto (martelo/carrinho entrou nele):
             * so bloqueia andar mais p/ dentro; sair vale. */
            float cxb = (minx + maxx) * 0.5f;
            if (e->x > minx && e->x < maxx &&
                fabsf(nx - cxb) > fabsf(e->x - cxb))
                continue;
            return 1;
        }
    }
    for (i = 0; i < g->level.crate_count; i++) {
        Rb4Crate *c = &g->level.crates[i];
        if (c->x + c->w < nx - half + 1.0f ||
            c->x > nx + half - 1.0f)
            continue;
        if (c->y > e->y + hh - 20.0f || c->y + c->h < e->y)
            continue;
        if (c->y + c->h > e->y - hh + 1.0f &&
            c->y < e->y + hh - 1.0f)
            return 1;
    }
    return 0;
}
static int square_blocked_terrain(Rb4Game *g, Rb4Enemy *e,
                                  float nx)
{
    int i;
    float half = e->w * 0.5f, hh = e->h * 0.5f;
    if (nx - half < 0.0f || nx + half > g->level.width) return 1;
    /* v230 (Lucas): os quadrados atravessavam o boss do
     * mundo 1. Na fase 15 o chefe e corpo solido p/ os
     * lacaios (quadrado e Minotauro): o tombo/patrulha
     * vira antes de entrar nele e a carga do Minotauro
     * para nele, igual a parede. Sair de uma sobreposicao
     * (chefe investiu p/ cima) continua valendo. */
    if (g->level.id == 15 && e->is_minion &&
        g->level.boss.present && !g->level.boss.defeated) {
        Rb4Boss *b = &g->level.boss;
        float bh = (e->w + b->w) * 0.5f;
        if (fabsf(e->y - b->y) < (e->h + b->h) * 0.5f &&
            fabsf(nx - b->x) < bh - 1.0f &&
            fabsf(nx - b->x) < fabsf(e->x - b->x))
            return 1;
    }
    for (i = 0; i < g->level.segment_count; i++) {
        const Rb4Segment *sg = &g->level.segments[i];
        /* v129: rejeita por bbox antes (1024 segmentos na 51) */
        if (sg->maxx < nx - half || sg->minx > nx + half ||
            sg->maxy < e->y - half || sg->miny > e->y + half)
            continue;
        if (fabsf(sg->y2 - sg->y1) < fabsf(sg->x2 - sg->x1) * 0.8f)
            continue;
        /* v168 (fase 44): mesma excecao de degrau do
         * boom_blocked. Sem ela o ach8 ficava preso p/
         * sempre na depressao do button1: os degraus
         * verticais de 17 px bloqueavam o tombo nos dois
         * sentidos. Degrau transponivel e o segmento cujo
         * TOPO fica abaixo do topo do inimigo (miny), ou
         * que termina acima do centro dele (maxy: passa
         * por baixo). v176 (Lucas fase 2: quadrado
         * atravessando a parede): a segunda condicao era
         * maxy < fundo-2, e a parede do plato termina
         * ~9 px acima do chao (segmento 370..480, fundo
         * do quadrado ~490) -- virava "degrau" e ele
         * tombava p/ dentro do plato ate o limite da
         * patrulha (x=3096, parede em 3063). Parede que
         * desce ate a metade inferior do corpo bloqueia:
         * o vao sob ela (9 px) nao cabe o quadrado. */
        /* v226 (Lucas video v225): degrau transponivel e
         * so o de ate ~20 px (topo perto do fundo do
         * corpo). A excecao antiga (topo abaixo do topo
         * do inimigo) tratava a parede da fase 39 (topo
         * 39 px acima do fundo do Boombox) como degrau:
         * ele atravessava a parede e o assentamento
         * subia ele pela face ate o topo. */
        if (sg->miny > e->y + hh - 20.0f ||
            sg->maxy < e->y)
            continue;
        if (segment_intersects_rect(sg, nx - half + 1.0f,
                                    e->y - half + 1.0f,
                                    e->w - 2.0f, e->h - 2.0f))
            return 1;
    }
    return 0;
}
static int square_blocked(Rb4Game *g, Rb4Enemy *e, float nx)
{
    return square_blocked_terrain(g, e, nx) ||
           enemy_blocked_by_bodies(g, e, nx);
}
/* v148: parede p/ perseguição do boom. No original ele é corpo
 * físico e fica preso; aqui a perseguição somava x sem checar e
 * atravessava parede (fases 62/67). Só barra segmento íngreme que
 * abrange toda a altura do boom: degrau de ~45px continua
 * transponível pelo assentamento enemy_ground_y. */
static int boom_blocked(Rb4Game *g, Rb4Enemy *e, float nx)
{
    int i;
    float half = e->w * 0.5f, hh = e->h * 0.5f;
    if (nx - half < 0.0f || nx + half > g->level.width) return 1;
    for (i = 0; i < g->level.segment_count; i++) {
        const Rb4Segment *sg = &g->level.segments[i];
        if (sg->maxx < nx - half || sg->minx > nx + half ||
            sg->maxy < e->y - hh || sg->miny > e->y + hh)
            continue;
        if (fabsf(sg->y2 - sg->y1) < fabsf(sg->x2 - sg->x1) * 0.8f)
            continue;
        /* v176: idem square_blocked -- degrau e topo baixo
         * (miny) ou segmento que termina acima do centro
         * (maxy); parede que desce a metade inferior do
         * corpo bloqueia mesmo terminando acima do chao. */
        /* v226 (Lucas video v225): degrau transponivel e
         * so o de ate ~20 px (topo perto do fundo do
         * corpo). A excecao antiga (topo abaixo do topo
         * do inimigo) tratava a parede da fase 39 (topo
         * 39 px acima do fundo do Boombox) como degrau:
         * ele atravessava a parede e o assentamento
         * subia ele pela face ate o topo. */
        if (sg->miny > e->y + hh - 20.0f ||
            sg->maxy < e->y)
            continue;
        if (segment_intersects_rect(sg, nx - half + 1.0f,
                                    e->y - hh + 1.0f,
                                    e->w - 2.0f, e->h - 2.0f))
            return 1;
    }
    return enemy_blocked_by_bodies(g, e, nx);
}
/* v223 (Lucas): Boombox nao atravessa o Boss. No ato
 * final ele seguia reto pela arena e passava por dentro
 * do chefe parado no canto (a explosao ainda saia nele
 * pelo raio). O chefe e corpo solido p/ ele: para
 * encostado na borda de colisao dele, dos dois lados,
 * e a explosao encostada continua tirando coracao dele
 * (distancia entre centros ~96 < raio 90+70). So vale
 * no chefe 45 ato final, onde o Boombox existe; nas
 * outras fases nada muda. Se ja estiver sobreposto
 * (chefe entrou nele), sai pelo lado mais perto. */
static float boom_boss_limit(Rb4Game *g, Rb4Enemy *e, float nx)
{
    Rb4Boss *b = &g->level.boss;
    float half, left, right;
    if (g->level.id != 45 || !b->present || b->defeated ||
        b->phase != 2)
        return nx;
    if (fabsf(e->y - b->y) >= (e->h + b->h) * 0.5f)
        return nx;
    half = (e->w + b->w) * 0.5f;
    left = b->x - half;
    right = b->x + half;
    if (e->x <= left && nx > left) return left;
    if (e->x >= right && nx < right) return right;
    if (e->x > left && e->x < right)
        return e->x <= b->x ? left : right;
    return nx;
}
static void enemy_defeated_ex(Rb4Game *g, Rb4Enemy *e, int stomp)
{
    if (!e->alive) return;
    e->alive = 0;
    /* v181: 12 quadros da explosao original a 30 fps. */
    e->squash_t = 0.40f;
    grant_achievement(g, e->ach_id);
    if (!e->counted) {
        e->counted = 1;
        /* v161D/v169: arma do chefe nao e ponto de medalha
         * (helper unico; total ja a exclui). */
        if (enemy_counts_for_medal(g, e))
            g->enemies_defeated++; /* explosao conta p/ medalha */
    }
    /* v103: autodestruicao (alien/boom) sem som de pisada.
     * v204 (auditoria v203): morte do inimigo emite tambem
     * ENEMY_DEATH (box_boom, trigger provado); o mixer
     * coalesce STOMP+ENEMY_DEATH numa voz so, pois
     * pisada.pcm/inimigo-morte.pcm sao a mesma onda
     * (v169: sem dobrar volume). Grito box_fall segue so
     * do inimigo caindo no abismo, nunca da caixa. */
    if (stomp) g->audio_events |= RB4_SFX_STOMP |
                                  RB4_SFX_ENEMY_DEATH;
    /* v166 (Lucas): particulas pretas saem do inimigo
     * derrotado (qualquer jeito: pisada, caixa, pedra,
     * explosao). Pool circular, sem asset novo. */
    {
        int i;
        for (i = 0; i < 22; i++) {
            int k = g->blk_head;
            float ang = (float)i * 2.39996f;
            float spd = 60.0f + (float)(i % 7) * 26.0f;
            g->blk_head = (g->blk_head + 1) % 96;
            g->blk_px[k] = e->x; g->blk_py[k] = e->y;
            g->blk_vx[k] = cosf(ang) * spd;
            g->blk_vy[k] = sinf(ang) * spd - 90.0f;
            g->blk_life[k] = 0.45f + (float)(i % 4) * 0.05f;
        }
    }
}
static void enemy_defeated(Rb4Game *g, Rb4Enemy *e)
{ enemy_defeated_ex(g, e, 1); }
static void square_crush(Rb4Game *g, Rb4Enemy *e)
{
    /* v99/v204: ENEMY_DEATH e STOMP sao o mesmo box_boom;
     * eventos os dois, uma voz so no mixer. */
    enemy_defeated(g, e);
}
static void square_push(Rb4Game *g, Rb4Enemy *e, float dir,
                        float amount, float pusher_vx)
{
    float nx;
    if (amount <= 0.0f || dir == 0.0f) return;
    nx = e->x + dir * amount;
    if (square_blocked(g, e, nx)) {
        /* Prensado contra a parede: esmagado (v38). */
        square_crush(g, e);
        return;
    }
    /* v235 (Lucas fase 2): empurrado no sentido do tombo,
     * o pivo andava junto e o pouso do tombo caia dentro
     * da parede do plato mesmo com o centro ainda fora.
     * Limita o empurrao p/ o pouso (pivo+meia largura)
     * nao entrar no terreno; ja sem espaco p/ pousar,
     * prensado = esmagado (v38). */
    if ((dir > 0.0f) == (e->dir > 0.0f)) {
        float half = e->w * 0.5f;
        float pouso = e->roll_pivot_x + e->dir * half;
        if (square_blocked_terrain(g, e,
                                   pouso + dir * amount)) {
            float lo = 0.0f, hi = amount;
            int k;
            if (square_blocked_terrain(g, e, pouso)) {
                square_crush(g, e);
                return;
            }
            for (k = 0; k < 14; k++) {
                float mid = (lo + hi) * 0.5f;
                if (square_blocked_terrain(g, e,
                                           pouso + dir * mid))
                    hi = mid;
                else lo = mid;
            }
            amount = lo;
            nx = e->x + dir * amount;
            if (amount < 0.01f) {
                square_crush(g, e);
                return;
            }
        }
    }
    /* v165 (Lucas: "inimigos ficando parados"): quadrado em
     * patrulha que tomba contra caixa/pedra PARADA era
     * empurrado de volta todo quadro e tombava no mesmo
     * lugar para sempre (fase 2: preso na caixa box1 em
     * x=2560; foto dele encostado na pedra). Obstaculo
     * parado nao e empurrao: vira de direcao e patrulha
     * para o outro lado, como no original fisico. Caixa/
     * pedra em movimento continua empurrando/esmagando. */
    if (e->patrol && fabsf(pusher_vx) < 30.0f &&
        ((dir > 0.0f) != (e->dir > 0.0f))) {
        e->dir = -e->dir;
        e->phase = 0.0f;
        e->roll_pause = 0.0f; /* v180: virada sem congelar inclinado */
        e->roll_pivot_x = e->x + e->dir * e->w * 0.5f;
        e->roll_base_deg = e->roll_deg;
    }
    e->x = nx;
    e->roll_pivot_x += dir * amount;
    e->roll_deg += dir * amount / e->w * 90.0f;
    e->roll_base_deg += dir * amount / e->w * 90.0f;
    if (e->x < e->min_x) e->min_x = e->x;
    if (e->x > e->max_x) e->max_x = e->x;
}
static void collide_square_pushers(Rb4Game *g, Rb4Enemy *e)
{
    int i;
    float half = e->w * 0.5f;
    if (e->type != RB4_ENEMY_SQUARE || !e->alive) return;
    for (i = 0; i < g->level.crate_count && e->alive; i++) {
        Rb4Crate *c = &g->level.crates[i];
        float ox = (c->w * 0.5f + half) -
                   fabsf(e->x - (c->x + c->w * 0.5f));
        float oy = (c->h * 0.5f + half) -
                   fabsf(e->y - (c->y + c->h * 0.5f));
        if (ox <= 0.0f || oy <= 0.0f) continue;
        if (c->vy > 60.0f && c->y + c->h < e->y + half &&
            oy > 8.0f) {
            square_crush(g, e);       /* caixa caiu em cima */
        } else if (ox < oy + 20.0f && oy > 12.0f) {
            /* v166: quem esta SOBRE a caixa nao e empurrado
             * de lado para fora dela (fase 9 flutuando). */
            float dir = e->x >= c->x + c->w * 0.5f ? 1.0f : -1.0f;
            square_push(g, e, dir, ox, c->vx);
        }
    }
    for (i = 0; i < g->level.special_count && e->alive; i++) {
        Rb4Special *sp = &g->level.specials[i];
        float cx, cy, dx, dy, d;
        if (sp->type != RB4_SPECIAL_BOULDER) continue;
        cx = clampf(sp->x, e->x - half, e->x + half);
        cy = clampf(sp->y, e->y - half, e->y + half);
        dx = sp->x - cx; dy = sp->y - cy;
        d = sqrtf(dx * dx + dy * dy);
        if (d >= sp->r) continue;
        if (((sp->y < e->y - half * 0.4f &&
              (sp->vy > 60.0f || fabsf(sp->vx) > 55.0f)) ||
             fabsf(sp->vx) > 130.0f) &&
            sp->r - d > 3.0f) {
            square_crush(g, e);       /* pedra rolou/caiu por cima */
        } else {
            float dir = e->x >= sp->x ? 1.0f : -1.0f;
            square_push(g, e, dir, sp->r - d, sp->vx);
        }
    }
    /* v226 (Lucas foto fase 8): inimigo sem colisao com o
     * martelo -- a cabeca caia nele e ele ficava vivo ao
     * lado, na zona de pouso. Martelo em movimento esmaga;
     * parado empurra p/ fora. */
    for (i = 0; i < g->level.body_count && e->alive; i++) {
        Rb4Body *b = &g->level.bodies[i];
        float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
        float ox, oy;
        int pi, np;
        if (b->kind != RB4_BODY_HAMMER) continue;
        if (fabsf(b->x - e->x) > b->w + 320.0f ||
            fabsf(b->y - e->y) > b->h + 320.0f)
            continue; /* v226 perf */
        np = body_poly_total(g, b);
        for (pi = 0; pi < np; pi++) {
            int nv, vi;
            const float (*v)[2] = body_poly_verts(g, b, pi, &nv);
            for (vi = 0; vi < nv; vi++) {
                float wx, wy;
                poly_world_vert(b, v, vi, &wx, &wy);
                if (wx < minx) minx = wx;
                if (wx > maxx) maxx = wx;
                if (wy < miny) miny = wy;
                if (wy > maxy) maxy = wy;
            }
        }
        if (maxx < -1e8f) continue;
        ox = (maxx < e->x + half ? maxx : e->x + half) -
             (minx > e->x - half ? minx : e->x - half);
        oy = (maxy < e->y + half ? maxy : e->y + half) -
             (miny > e->y - half ? miny : e->y - half);
        if (ox <= 2.0f || oy <= 2.0f) continue;
        if (fabsf(b->ang_vel) > 25.0f || b->vy > 60.0f ||
            fabsf(b->vx) > 60.0f)
            square_crush(g, e);
        else {
            float dir = e->x >= (minx + maxx) * 0.5f ? 1.0f
                                                     : -1.0f;
            square_push(g, e, dir, ox, 0.0f);
        }
    }
    /* v98: disco/trono dinamico esmaga cubo (tronco fase 16). */
    for (i = 0; i < g->level.body_count && e->alive; i++) {
        Rb4Body *b = &g->level.bodies[i];
        float cx, cy, dx, dy, d;
        if (b->dynamic != 2 || b->radius <= 40.0f) continue;
        cx = clampf(b->x, e->x - half, e->x + half);
        cy = clampf(b->y, e->y - half, e->y + half);
        dx = b->x - cx; dy = b->y - cy;
        d = sqrtf(dx * dx + dy * dy);
        if (d >= b->radius) continue;
        if (fabsf(b->vx) > 35.0f && b->radius - d > 3.0f)
            square_crush(g, e);
        else {
            float dir = e->x >= b->x ? 1.0f : -1.0f;
            square_push(g, e, dir, b->radius - d, b->vx);
        }
    }
}

static int cena_boss_da_fase(int level);
static void cena_iniciar(Rb4Game *g, int id, int next_level, int ret);
/* v167: apoio logo abaixo dos pes (caixa/corpo/terreno),
 * p/ agua nao afogar quem esta pousando/em cima de apoio
 * mergulhado sob a superficie (fases 9/12). */
static int player_support_below(Rb4Game *g, float tol)
{
    float feet = g->py + g->level.player_radius;
    int i;
    if (g->gravity_dir <= 0.0f) return 0;
    for (i = 0; i < g->level.crate_count; i++) {
        Rb4Crate *c = &g->level.crates[i];
        if (g->px >= c->x - 4.0f && g->px <= c->x + c->w + 4.0f &&
            c->y >= feet - 10.0f && c->y <= feet + tol)
            return 1;
    }
    for (i = 0; i < g->level.body_count; i++) {
        Rb4Body *b = &g->level.bodies[i];
        float minx, maxx, top;
        int pi, np;
        if (b->sensor) continue;
        if (b->kind == RB4_BODY_DOOR && v71_door_open(g, b))
            continue;
        if (b->radius > 0.0f) {
            minx = b->x - b->radius; maxx = b->x + b->radius;
            top = b->y - b->radius;
        } else {
            np = body_poly_total(g, b);
            minx = 1e18f; maxx = -1e18f; top = 1e18f;
            for (pi = 0; pi < np; pi++) {
                int nv, vi;
                const float (*v)[2] = body_poly_verts(g, b, pi, &nv);
                for (vi = 0; vi < nv; vi++) {
                    float wx, wy;
                    poly_world_vert(b, v, vi, &wx, &wy);
                    if (wx < minx) minx = wx;
                    if (wx > maxx) maxx = wx;
                    if (wy < top) top = wy;
                }
            }
            if (minx > maxx) continue;
        }
        if (g->px >= minx - 4.0f && g->px <= maxx + 4.0f &&
            top >= feet - 10.0f && top <= feet + tol)
            return 1;
    }
    {
        float sy;
        if (rb4_terrain_surface_y(g, g->px, feet - 10.0f,
                                  feet + tol, &sy))
            return 1;
    }
    return 0;
}

/* v178 (frente C bug 2): apoio so protege do afogamento se
 * a bolinha esta apoiada perto da superficie (caixa da 9:
 * centro acima; plataforma mergulhada da 12: centro ~7 px
 * abaixo; borda do lago da 9 apoiado na margem
 * ~50 px abaixo -- v167). Apoio submerso fundo (fundo da piscina
 * da fase 11, centro ~113 px abaixo da superficie) nao
 * protege: antes o jogador pousava no fundo, o afogamento
 * cancelava e ele andava vivo submerso. Limiar +72 fica
 * entre os dois casos com margem; a animacao de afogar
 * nao se autocancela porque no fundo nao ha apoio a 24 px
 * do alvo na superficie. */
static int water_support_safe(Rb4Game *g, float surface_y)
{
    return (g->grounded || player_support_below(g, 24.0f)) &&
           g->py <= surface_y + 72.0f;
}

#include "rb4_v71.inc"
#include "rb4_cena.inc"

/* v226 (Lucas, video v225): apoio REAL sob o inimigo --
 * topo de terreno/caixa/corpo a partir de 28 px acima do
 * fundo dele para baixo. enemy_ground_y ancorava no spawn
 * (init_y) e devolvia o proprio fundo sem apoio: o Boombox
 * perseguia voando a altura fixa sobre o vao da fase 39,
 * como PNG. Aqui, sem apoio = sem apoio: quem chama aplica
 * gravidade e ele cai, pousando no topo que encontrar. */
static int enemy_support_below(Rb4Game *g, Rb4Enemy *e,
                               float *out_top)
{
    float bottom = e->y + e->h * 0.5f;
    float best = 1e18f, surf;
    int i;
    if (rb4_terrain_surface_y(g, e->x, bottom - 28.0f,
                              g->level.height + 400.0f, &surf) &&
        surf < best)
        best = surf;
    for (i = 0; i < g->level.crate_count; i++) {
        Rb4Crate *c = &g->level.crates[i];
        if (e->x >= c->x && e->x <= c->x + c->w &&
            c->y >= bottom - 28.0f && c->y < best)
            best = c->y;
    }
    for (i = 0; i < g->level.body_count; i++) {
        Rb4Body *b = &g->level.bodies[i];
        float hw, hh, top;
        if (b->sensor) continue;
        if (!(b->dynamic == 2 || b->dynamic == 0)) continue;
        if (b->kind == RB4_BODY_BUTTON ||
            b->kind == RB4_BODY_DOOR) continue;
        if (strncmp(b->name, "hamPatch", 8) == 0) continue;
        if (strncmp(b->name, "link", 4) == 0) continue;
        body_half_g(g, b, &hw, &hh);
        if (e->x < b->x - hw || e->x > b->x + hw) continue;
        /* topo real na vertical do inimigo (verts da
         * prancha nascem em y=0: b->y-hh errava 11 px). */
        top = 1e18f;
        {   int pi, np = body_poly_total(g, b);
            for (pi = 0; pi < np; pi++) {
                int nv, vi;
                const float (*v)[2] =
                    body_poly_verts(g, b, pi, &nv);
                for (vi = 0; vi < nv; vi++) {
                    float wx, wy, wx2, wy2;
                    poly_world_vert(b, v, vi, &wx, &wy);
                    poly_world_vert(b, v, (vi + 1) % nv,
                                    &wx2, &wy2);
                    if ((e->x >= wx && e->x <= wx2) ||
                        (e->x >= wx2 && e->x <= wx)) {
                        float tt = wx2 != wx
                            ? (e->x - wx) / (wx2 - wx) : 0.0f;
                        float wyx = wy + (wy2 - wy) * tt;
                        if (wyx < top) top = wyx;
                    }
                }
            }
        }
        if (top > 1e17f) top = b->y - hh;
        if (top >= bottom - 28.0f && top < best) best = top;
    }
    if (best > 1e17f) return 0;
    *out_top = best;
    return 1;
}
/* v226: assentamento com gravidade do Boombox em carga:
 * apoiado assenta no topo; sem apoio cai acelerando e
 * pousa; caiu no abismo sai de jogo com o grito original. */
static void bomb_gravity_settle(Rb4Game *g, Rb4Enemy *e,
                                float dt)
{
    float bottom = e->y + e->h * 0.5f, sup;
    if (!enemy_support_below(g, e, &sup) ||
        sup > bottom + 10.0f) {
        e->vy += g->level.gravity * dt;
        e->y += e->vy * dt;
        if (enemy_support_below(g, e, &sup) &&
            e->y + e->h * 0.5f >= sup) {
            e->y = sup - e->h * 0.5f;
            e->vy = 0.0f;
        }
        if (e->y > g->level.height + 300.0f) {
            g->audio_events |= RB4_SFX_ENEMY_FALL;
            enemy_defeated_ex(g, e, 0);
        }
        return;
    }
    e->vy = 0.0f;
    {   float ty = sup - e->h * 0.5f;
        float dy = (ty - e->y) * 0.35f;
        float mx = 240.0f * dt;
        if (dy > mx) dy = mx;
        else if (dy < -mx) dy = -mx;
        e->y += dy;
    }
}

/* v165: obstaculo solido (caixa/pedra/disco) na posicao nx
 * do inimigo em patrulha simples (ach/bomb/alien/ram somavam
 * x sem checar: atravessavam ou ficavam pinados). Terreno
 * continua pela faixa de patrulha dos dados. */
static int enemy_obstacle_blocked(Rb4Game *g, Rb4Enemy *e, float nx)
{
    int i;
    float half = e->w * 0.5f, hh = e->h * 0.5f;
    /* v168 (fase 52): alien/bomb/ach respeitam parede de
     * terreno ingreme, reusando o boom_blocked (com excecao
     * de degrau). O alien2 atravessava a parede do andar
     * superior, caia p/ o inferior e nunca voltava. Escopo:
     * so esses behaviors; ram/boom-patrol intactos. */
    if ((e->behavior == RB4_BEHAVIOR_ALIEN ||
         e->behavior == RB4_BEHAVIOR_BOMB ||
         e->behavior == RB4_BEHAVIOR_ACH) &&
        boom_blocked(g, e, nx))
        return 1;
    /* v230 (Lucas): Minotauro lacaio da fase 15 tambem
     * nao atravessa o boss (patrulha vira nele). */
    if (g->level.id == 15 && e->is_minion &&
        g->level.boss.present && !g->level.boss.defeated) {
        Rb4Boss *b = &g->level.boss;
        if (fabsf(e->y - b->y) < (e->h + b->h) * 0.5f &&
            fabsf(nx - b->x) < (e->w + b->w) * 0.5f - 1.0f &&
            fabsf(nx - b->x) < fabsf(e->x - b->x))
            return 1;
    }
    for (i = 0; i < g->level.crate_count; i++) {
        Rb4Crate *c = &g->level.crates[i];
        if (fabsf(nx - (c->x + c->w * 0.5f)) < c->w * 0.5f + half &&
            fabsf(e->y - (c->y + c->h * 0.5f)) < c->h * 0.5f + hh - 4.0f)
            return 1;
    }
    for (i = 0; i < g->level.special_count; i++) {
        Rb4Special *sp = &g->level.specials[i];
        float cx, cy, dx, dy;
        if (sp->type != RB4_SPECIAL_BOULDER) continue;
        cx = clampf(sp->x, nx - half, nx + half);
        cy = clampf(sp->y, e->y - hh, e->y + hh);
        dx = sp->x - cx; dy = sp->y - cy;
        if (dx * dx + dy * dy < sp->r * sp->r) return 1;
    }
    return 0;
}
/* v193 (fase 9): quadrado roll sobre caixa/corpo estatico
 * vira na borda do apoio em vez de cair dele em <1 s (no
 * original fica sobre a caixa ate o jogador pisar; patrulha
 * do XML [397,877] e maior que a caixa [515,627]). So apoio
 * elevado sem terreno no mesmo nivel a frente: patrulha no
 * chao, virada em parede (fase 2) e queda p/ terreno no
 * mesmo nivel nao mudam. Velocidade v179 intocada. */
static int enemy_support_at(Rb4Game *g, float x, float bottom)
{
    int i;
    for (i = 0; i < g->level.crate_count; i++) {
        Rb4Crate *c = &g->level.crates[i];
        if (x >= c->x && x <= c->x + c->w &&
            fabsf(c->y - bottom) < 36.0f)
            return 1;
    }
    for (i = 0; i < g->level.body_count; i++) {
        Rb4Body *b = &g->level.bodies[i];
        float hw, hh, top;
        if (b->sensor || b->dynamic != 0 ||
            b->kind == RB4_BODY_BUTTON ||
            b->kind == RB4_BODY_DOOR)
            continue;
        body_half_g(g, b, &hw, &hh);
        top = b->y - hh * g->gravity_dir;
        if (x >= b->x - hw && x <= b->x + hw &&
            fabsf(top - bottom) < 36.0f)
            return 1;
    }
    return 0;
}
static int enemy_edge_turn(Rb4Game *g, Rb4Enemy *e)
{
    float bottom = e->y + e->h * 0.5f * g->gravity_dir;
    float nx = e->x + e->dir * e->w;
    float surf;
    if (!e->patrol || e->phase != 0.0f) return 0;
    if (!enemy_support_at(g, e->x, bottom)) return 0;
    if (enemy_support_at(g, nx, bottom)) return 0;
    /* terreno no mesmo nivel a frente: desce/anda normal */
    if (rb4_terrain_surface_y(g, nx, bottom - 36.0f,
                              bottom + 36.0f, &surf))
        return 0;
    return 1;
}

static void update_entities(Rb4Game *g, float dt)
{
    Rb4Level *lv = &g->level;
    float r = lv->player_radius;
    int i;

    if (g->invuln_t > 0.0f) g->invuln_t -= dt;
    if (g->spawn_invuln_t > 0.0f) g->spawn_invuln_t -= dt;
    if (g->hurt_blink_t > 0.0f) g->hurt_blink_t -= dt;

    /* Inimigos por behavior (v73): roll/static/ram/ach/ninja/
     * bomb/alienLaser/boomChase. Esquema antigo cai em roll. */
    for (i = 0; i < lv->enemy_count; i++) {
        Rb4Enemy *e = &lv->enemies[i];
        float dxp;
        if (!e->alive) {
            if (e->squash_t > 0.0f) e->squash_t -= dt;
            continue;
        }
        /* Lacaio de chefe espera fora da tela ate a fase de
         * lacaios (antes caia e ativava ja na intro, e home_y
         * era sobrescrito ao pousar, quebrando a fase 1). */
        if (e->is_minion && lv->boss.present &&
            !lv->boss.minions_spawned)
            continue;
        /* v228 chefe 15: Minotauros esperam a 2a onda. */
        if (e->is_minion && lv->id == 15 &&
            lv->boss.phase == 1 && lv->boss.shots_left == 1 &&
            e->behavior == RB4_BEHAVIOR_RAM)
            continue;
        if (!e->dropped) {
            float surf;
            e->vy += lv->gravity * dt;
            e->y += e->vy * dt;
            if (e->y > lv->height + 300.0f) {
                /* v182: inimigo caiu no abismo = box_fall
                 * (grito) original, uma vez, e sai de jogo
                 * (antes caia para sempre vivo). */
                g->audio_events |= RB4_SFX_ENEMY_FALL;
                enemy_defeated_ex(g, e, 0);
                continue;
            }
            if (rb4_terrain_surface_y(g, e->x, e->y,
                                      lv->height + 400.0f, &surf) &&
                e->y + e->h * 0.5f >= surf) {
                e->y = surf - e->h * 0.5f;
                e->init_y = e->y;
                e->home_y = e->y;
                e->roll_ground_y = surf;
                e->roll_pivot_x = e->x + e->dir * e->w * 0.5f;
                e->vy = 0.0f;
                e->dropped = 1;
            }
            continue;
        }
        dxp = g->px - e->x;
        e->t += dt;
        /* Fusivel bomb/boom. */
        if (e->fuse_t > 0.0f) {
            /* v216 (Lucas): Boombox viu a bolinha = fusivel
             * de 4 s correndo atras dela a 2x a velocidade
             * dele (igual o Minotauro); explode ao fim dos
             * 4 s.
             * v221 (Lucas, vendo o video v220): quando ele
             * ve o jogador ele deve CORRER atras dele. A
             * direcao era travada no instante em que via:
             * a bolinha pulava por cima e ele seguia reto
             * para o outro lado, parando encostado no chefe
             * em vez de correr atras dela. Agora a direcao
             * acompanha a bolinha a cada passo (vira atras
             * dela se ela passar para tras) e nao para
             * encostado no chefe. Zona morta de 12 px p/
             * nao tremer quando esta em cima dela. */
            if (e->behavior == RB4_BEHAVIOR_BOMB) {
                float antes = e->fuse_t;
                /* v222 (video original do chefe 45):
                 * pulando por cima dele, ele segue reto
                 * um pouco antes de virar atras dela --
                 * e assim que a explosao sai no chefe.
                 * Atraso de virada de 1,2 s (e->t). */
                if (fabsf(dxp) > 12.0f) {
                    float quer = dxp > 0.0f ? 1.0f : -1.0f;
                    if (quer == e->dir) e->t = 0.0f;
                    else if (e->t >= 1.2f) {
                        e->dir = quer;
                        e->t = 0.0f;
                    }
                }
                if (e->speed > 0.0f &&
                    !boom_blocked(g, e,
                                  e->x + e->dir * e->speed * dt)) {
                    /* v223: para encostado no chefe, sem
                     * atravessar; tombo so pelo que andou. */
                    float nx = boom_boss_limit(g, e,
                        e->x + e->dir * e->speed * dt);
                    e->roll_deg += (nx - e->x) / e->w * 90.0f;
                    e->x = nx;
                    if (lv->id == 45 && lv->boss.present) {
                        if (e->x < 40.0f) e->x = 40.0f;
                        if (e->x > 920.0f) e->x = 920.0f;
                    } else if (e->patrol &&
                               e->max_x > e->min_x) {
                        if (e->x < e->min_x) e->x = e->min_x;
                        if (e->x > e->max_x) e->x = e->max_x;
                    }
                }
                /* v226: gravidade/apoio real (antes voava
                 * a altura fixa sobre o vao). */
                bomb_gravity_settle(g, e, dt);
                if (!e->alive) continue;
                e->fuse_t -= dt;
                /* v217 (Lucas): apito original flashlight_blink
                 * so depois que o Boombox ve a bolinha, como
                 * bomba-relogio: comeca meio lento e acelera
                 * ate explodir. Tempos desde que viu: 0 (no
                 * gatilho), 0,75, 1,40, 1,95, 2,40, 2,75,
                 * 3,02, 3,24, 3,42, 3,57, 3,69, 3,79, 3,87
                 * e 3,93 s; abaixo, o mesmo em fusivel
                 * restante. Nada de laser_on aqui. */
                if (e->fuse_t > 0.0f) {
                    static const float apitos[] = {
                        3.25f, 2.60f, 2.05f, 1.60f, 1.25f,
                        0.98f, 0.76f, 0.58f, 0.43f, 0.31f,
                        0.21f, 0.13f, 0.07f
                    };
                    int ai;
                    for (ai = 0; ai < 13; ai++)
                        if (antes > apitos[ai] &&
                            e->fuse_t <= apitos[ai]) {
                            g->audio_events |=
                                RB4_SFX_BOOM_BEEP;
                            break;
                        }
                }
            } else
            e->fuse_t -= dt;
            if (e->fuse_t <= 0.0f) {
                float ex = e->x, ey = e->y;
                float rad = e->explode_radius > 0.0f
                                ? e->explode_radius : 90.0f;
                enemy_defeated_ex(g, e, 0);
                explode_at(g, ex, ey, rad);
                if (g->state != RB4_STATE_JOGANDO) return;
            }
            /* v105: bomba/boom com fusivel aceso ainda colide
             * (proximidade acendia antes do contato e o continue
             * pulava pisada/lateral: atravessava e morria na
             * explosao sem bounce, fases 34-44). */
            if (e->behavior == RB4_BEHAVIOR_BOMB ||
                e->behavior == RB4_BEHAVIOR_BOOM)
                goto enemy_carry; /* v106 acompanha prancha/esteira */
            continue;
        }
        if (e->behavior == RB4_BEHAVIOR_NINJA ||
            e->type == RB4_ENEMY_NINJA) {
            /* v178 (frente D 6): jogador fora da faixa nao
             * atrai o ninja p/ a borda: ele ficava pinado em
             * min_x/max_x saltando parado e machucando quem
             * encostasse, sem nunca patrulhar. Fora da faixa
             * ele patrulha; persegue quem entra nela. */
            if (fabsf(dxp) < 460.0f &&
                fabsf(g->py - e->init_y) < 260.0f &&
                g->px >= e->min_x && g->px <= e->max_x) {
                /* v108: ciclo comeca do chao ao entrar no raio
                 * (antes saltava ate 74px num frame). */
                if (!e->state) { e->state = 1; e->phase = 0.0f; }
                e->phase += dt;
                float f = e->phase / 1.1f;
                float old_x = e->x; /* v106 */
                f -= floorf(f);
                e->dir = dxp >= 0.0f ? 1.0f : -1.0f;
                if (f >= 0.62f && f - dt / 1.1f < 0.62f)
                    g->audio_events |= RB4_SFX_NINJA_PUNCH;
                if (f < 0.62f) {
                    e->x += e->dir * 215.0f * dt;
                    e->y = e->init_y -
                           sinf(f / 0.62f * (float)M_PI) * 74.0f;
                } else e->y = e->init_y;
                /* v102/v106: clamp so se ja estava dentro;
                 * spawn fora (26/29) entra andando, sem salto. */
                if (e->max_x > e->min_x &&
                    old_x >= e->min_x && old_x <= e->max_x) {
                    if (e->x < e->min_x) e->x = e->min_x;
                    if (e->x > e->max_x) e->x = e->max_x;
                }
            } else {
                e->state = 0;
                /* v108: assenta sem salto ao sair do raio. */
                if (e->y < e->init_y - 240.0f * dt)
                    e->y += 240.0f * dt;
                else e->y = e->init_y;
                if (e->patrol) {
                    /* v107: fora da patrulha (atraido), volta
                     * andando; clamp antigo teleportava ~1090px. */
                    if (e->x < e->min_x) e->dir = 1.0f;
                    else if (e->x > e->max_x) e->dir = -1.0f;
                    e->x += e->dir * e->speed * dt;
                    if (e->x < e->min_x && e->dir < 0.0f) { e->x = e->min_x; e->dir = 1.0f; }
                    if (e->x > e->max_x && e->dir > 0.0f) { e->x = e->max_x; e->dir = -1.0f; }
                }
            }
        } else if (e->behavior == RB4_BEHAVIOR_RAM && e->hp > 1) {
            /* Taran: patrulha, carrega no jogador, cansa. */
            if (e->state == 0) {
                if (enemy_obstacle_blocked(g, e,
                        e->x + e->dir * e->speed * dt))
                    e->dir = -e->dir; /* v165: vira no obstaculo */
                else {
                    float nx = e->x + e->dir * e->speed * dt;
                    /* v233: patrulha para na borda da faixa
                     * ao cruzar de dentro; ja fora da faixa
                     * (apos a carga continua) volta andando
                     * p/ ela, sem teleporte p/ min/max. */
                    if (e->x >= e->min_x && nx < e->min_x) {
                        nx = e->min_x; e->dir = 1.0f;
                    } else if (e->x <= e->max_x && nx > e->max_x) {
                        nx = e->max_x; e->dir = -1.0f;
                    }
                    e->roll_deg += (nx - e->x) / e->w * 90.0f;
                    e->x = nx;
                }
                if (e->x < e->min_x && e->dir < 0.0f) e->dir = 1.0f;
                if (e->x > e->max_x && e->dir > 0.0f) e->dir = -1.0f;
                if (fabsf(dxp) < 430.0f &&
                    fabsf(g->py - e->y) < 95.0f &&
                    ((dxp > 0.0f) == (e->dir > 0.0f))) {
                    e->state = 1; e->t = 0.0f;
                    /* v217 (Lucas): box_seeyou original so
                     * quando o Minotauro ve a bolinha e
                     * parte para a carga atras dela. */
                    g->audio_events |= RB4_SFX_RAM_SEE_YOU;
                }
            } else if (e->state == 1 || e->state == 3) {
                /* v233 (Lucas): a corrida de todos os
                 * Minotauros e continua. Antes ela parava
                 * por tempo (0,95 s = 323 px, menos que o
                 * alcance de visao de 430 px) ou no limite
                 * da faixa de patrulha, antes de atingir a
                 * bolinha. Agora carrega sem parar ate
                 * passar reto por ela sem acertar (state 3)
                 * e so para 1,0 s depois de passar. Parede/
                 * chefe (square_blocked) ainda para a carga. */
                e->x += e->dir * 340.0f * dt;
                e->roll_deg += e->dir * 340.0f * dt / e->w * 90.0f;
                if (square_blocked(g, e, e->x + e->dir * e->w * 0.6f) ||
                    (e->state == 3 && e->t >= 1.0f)) {
                    e->state = 2; e->t = 0.0f;
                    /* v106: nao patrulha de cabeca para baixo. */
                    e->roll_deg = floorf(e->roll_deg / 360.0f + 0.5f) * 360.0f;
                } else if (e->state == 1 &&
                           ((e->dir > 0.0f && dxp < 0.0f) ||
                            (e->dir < 0.0f && dxp > 0.0f))) {
                    /* passou reto sem acertar: conta 1,0 s */
                    e->state = 3; e->t = 0.0f;
                }
            } else {
                if (e->t > 0.85f) { e->state = 0; e->t = 0.0f; }
            }
            {   /* v107: assentamento sem salto (>4px/frame) */
                float ty = enemy_ground_y(g, e) - e->h * 0.5f;
                float dy = (ty - e->y) * 0.35f;
                float mx = 240.0f * dt;
                if (dy > mx) dy = mx; else if (dy < -mx) dy = -mx;
                e->y += dy;
            }
        } else if (e->behavior == RB4_BEHAVIOR_BOOM) {
            /* Cave/Boom: persegue e explode perto. */
            float d2 = dxp * dxp + (g->py - e->y) * (g->py - e->y);
            /* v162: phase=2 original = parado e nao enxerga o
             * jogador (sem perseguir, sem fusivel por visao);
             * phase=-2 = parado mas vigilante (fusivel por
             * proximidade, sem perseguir andando). Evidencia:
             * Enemy/TaranBox/BoomBox do libcocos2dcpp.so. */
            int parado = (e->phase_raw == 2.0f);
            int vigia = (e->phase_raw == -2.0f);
            if (!parado && d2 < 85.0f * 85.0f) { /* v106 raio 90 */
                e->fuse_t = e->fuse > 0.0f ? e->fuse : 0.8f; g->audio_events |= RB4_SFX_BOOM_ANGRY;
            } else if (!parado && !vigia && d2 < 540.0f * 540.0f &&
                       fabsf(g->py - e->y) < 240.0f) {
                e->dir = dxp >= 0.0f ? 1.0f : -1.0f;
                /* v148: não atravessa parede na perseguição. */
                if (!boom_blocked(g, e, e->x + e->dir * 155.0f * dt))
                    e->x += e->dir * 155.0f * dt;
                /* v123: clamp so com patrulha de verdade;
                 * boom patrol=0 (27 no m5) persegue livre,
                 * como no original (antes min=max prendia). */
                if (e->patrol && e->max_x > e->min_x) {
                    if (e->x < e->min_x) e->x = e->min_x;
                    if (e->x > e->max_x) e->x = e->max_x;
                }
                /* v105: separacao minima entre booms. */
                {
                    int j2;
                    for (j2 = 0; j2 < lv->enemy_count; j2++) {
                        Rb4Enemy *o = &lv->enemies[j2];
                        float dd;
                        if (j2 == i || !o->alive ||
                            o->behavior != RB4_BEHAVIOR_BOOM)
                            continue;
                        if (fabsf(o->y - e->y) > 60.0f) continue;
                        dd = e->x - o->x;
                        if (fabsf(dd) < 44.0f) {
                            float sx = e->x + (dd >= 0.0f ? 1.0f : -1.0f) *
                                    (44.0f - fabsf(dd)) * 0.5f;
                            /* v148: separação também não empurra
                             * através de parede. */
                            if (!boom_blocked(g, e, sx)) e->x = sx;
                            if (e->patrol && e->max_x > e->min_x) {
                                if (e->x < e->min_x) e->x = e->min_x;
                                if (e->x > e->max_x) e->x = e->max_x;
                            }
                        }
                    }
                }
            } else if (e->patrol) {
                if (enemy_obstacle_blocked(g, e,
                        e->x + e->dir * e->speed * dt))
                    e->dir = -e->dir; /* v165: vira no obstaculo */
                else
                    e->x += e->dir * e->speed * dt;
                if (e->x < e->min_x && e->dir < 0.0f) { e->x = e->min_x; e->dir = 1.0f; }
                if (e->x > e->max_x && e->dir > 0.0f) { e->x = e->max_x; e->dir = -1.0f; }
            }
            {   /* v107: assentamento sem salto (>4px/frame) */
                float ty = enemy_ground_y(g, e) - e->h * 0.5f;
                float dy = (ty - e->y) * 0.35f;
                float mx = 240.0f * dt;
                if (dy > mx) dy = mx; else if (dy < -mx) dy = -mx;
                e->y += dy;
            }
        } else if (e->behavior == RB4_BEHAVIOR_ALIEN) {
            /* Alien: 2 tiros de laser e se destroi.
             * v111: e->dir e a direcao da patrulha; a mira e
             * separada. Antes dir era sobrescrito mirando o
             * jogador todo frame e a patrulha morria (alien
             * pinado em min_x nas 52/53, seguindo o x do
             * jogador de outro andar na 51). */
            float aim = fabsf(dxp) > 30.0f
                            ? (dxp >= 0.0f ? 1.0f : -1.0f)
                            : e->dir;
            if (e->patrol && e->shots_left > 0) {
                if (enemy_obstacle_blocked(g, e,
                        e->x + e->dir * e->speed * dt))
                    e->dir = -e->dir; /* v165: vira no obstaculo */
                else
                    e->x += e->dir * e->speed * dt;
                if (e->x < e->min_x && e->dir < 0.0f) { e->x = e->min_x; e->dir = 1.0f; }
                if (e->x > e->max_x && e->dir > 0.0f) { e->x = e->max_x; e->dir = -1.0f; }
            }
            if (e->phase_raw != 180.0f) {
                /* v107 assentamento; v123 alien de teto (58)
                 * fica pendurado, sem cair p/ plataforma. */
                float ty = enemy_ground_y(g, e) - e->h * 0.5f;
                float dy = (ty - e->y) * 0.35f;
                float mx = 240.0f * dt;
                if (dy > mx) dy = mx; else if (dy < -mx) dy = -mx;
                e->y += dy;
            }
            if (e->shots_left > 0) {
                if (fabsf(dxp) < 660.0f &&
                    fabsf(g->py - e->y) < 230.0f && e->t > 1.15f) {
                    float vx = aim * 440.0f; /* v111: mira */
                    float vy = 0.0f; /* v81: tiro horizontal */
                    /* v117: som so dentro do recorte do zoom */
                    if (fabsf(dxp) < 570.0f)
                        g->audio_events |= RB4_SFX_RAY;
                    spawn_projectile_ex(g, e->x + aim * 34.0f,
                                        e->y - 6.0f, vx, vy,
                                        1, 9.0f, 0.0f);
                    e->shots_left--;
                    e->t = 0.0f;
                }
            } else if (e->t > 0.85f) {
                /* v107 nao mudo; v204 idem enemy_defeated */
                g->audio_events |= RB4_SFX_STOMP |
                                   RB4_SFX_ENEMY_DEATH;
                enemy_defeated_ex(g, e, 0);
                continue;
            }
        } else if (e->behavior == RB4_BEHAVIOR_BOMB) {
            /* v216 (Lucas): Boombox igual o Minotauro do
             * mundo 1 -- quando ve a bolinha fica com 2x a
             * velocidade dele e corre atras dela; 4 s depois
             * de ver, explode (fusivel no ramo acima). Laser
             * sempre vermelho (desenho). Pisar explode na
             * hora (colisao abaixo). No chefe 45 vem da
             * direcao contraria do chefe (v208) e enxerga
             * dos dois lados na arena; nas outras fases
             * enxerga de frente, como o Minotauro, e o
             * phase=2 original continua parado/sem ver. */
            int chefe45 = lv->id == 45 && lv->boss.present &&
                          lv->boss.phase == 2;
            /* v218 (Lucas): Boombox parado nos dados
             * (speed=0, fases 37/39/42/43/44) ficava todo
             * travado ao ver: dobrar zero continuava zero.
             * Base dele e a patrulha nominal do bomb
             * (82,5 x escala = 100,845); carga a 2x. */
            float base = e->speed0 > 0.0f ? e->speed0
                         : (chefe45 ? 100.0f : 100.845f);
            int ve = chefe45
                ? (fabsf(dxp) < 460.0f &&
                   fabsf(g->py - e->y) < 140.0f)
                : (e->phase_raw != 2.0f &&
                   fabsf(dxp) < 430.0f &&
                   fabsf(g->py - e->y) < 95.0f &&
                   ((dxp > 0.0f) == (e->dir > 0.0f)));
            if (e->state == 0 && ve) {
                e->state = 1; /* viu: carga atras dela */
                e->t = 0.0f;
                e->dir = dxp >= 0.0f ? 1.0f : -1.0f;
                e->speed = 2.0f * base;
                e->fuse_t = 4.0f;
                /* v220 (Lucas): Boombox so faz o som dos
                 * bips e o de explosao -- sem o grito
                 * (boom-bravo) ao ver a bolinha. */
                g->audio_events |= RB4_SFX_BOOM_BEEP;
            }
            if (e->state == 1) {
                /* carga: mesmo movimento do fusivel, com a
                 * direcao acompanhando a bolinha (v221) e
                 * o atraso de virada da v222. */
                if (fabsf(dxp) > 12.0f) {
                    float quer = dxp > 0.0f ? 1.0f : -1.0f;
                    if (quer == e->dir) e->t = 0.0f;
                    else if (e->t >= 1.2f) {
                        e->dir = quer;
                        e->t = 0.0f;
                    }
                }
                if (e->speed > 0.0f &&
                    !boom_blocked(g, e,
                                  e->x + e->dir * e->speed * dt)) {
                    /* v223: para encostado no chefe, sem
                     * atravessar; tombo so pelo que andou. */
                    float nx = boom_boss_limit(g, e,
                        e->x + e->dir * e->speed * dt);
                    e->roll_deg += (nx - e->x) / e->w * 90.0f;
                    e->x = nx;
                }
                if (chefe45) {
                    if (e->x < 40.0f) e->x = 40.0f;
                    if (e->x > 920.0f) e->x = 920.0f;
                } else if (e->patrol && e->max_x > e->min_x) {
                    if (e->x < e->min_x) e->x = e->min_x;
                    if (e->x > e->max_x) e->x = e->max_x;
                }
            } else if (chefe45) {
                float nx;
                e->speed = base;
                /* v223: idem antes de ver a bolinha. */
                nx = boom_boss_limit(g, e,
                    e->x + e->dir * e->speed * dt);
                e->roll_deg += (nx - e->x) / e->w * 90.0f;
                e->x = nx;
                if (e->x < 40.0f) { e->x = 40.0f; e->dir = 1.0f; }
                if (e->x > 920.0f) { e->x = 920.0f; e->dir = -1.0f; }
            } else if (e->patrol) {
                if (enemy_obstacle_blocked(g, e,
                        e->x + e->dir * e->speed * dt))
                    e->dir = -e->dir; /* v165: vira no obstaculo */
                else {
                    e->x += e->dir * e->speed * dt;
                    e->roll_deg += e->dir * e->speed * dt /
                                   e->w * 90.0f;
                }
                if (e->x < e->min_x && e->dir < 0.0f) { e->x = e->min_x; e->dir = 1.0f; }
                if (e->x > e->max_x && e->dir > 0.0f) { e->x = e->max_x; e->dir = -1.0f; }
            }
            /* v226: idem no ramo sem fusivel (patrulha
             * tambem cai da borda em vez de flutuar). */
            if (e->state == 1 || e->patrol)
                bomb_gravity_settle(g, e, dt);
            else {
                float ty = enemy_ground_y(g, e) - e->h * 0.5f;
                float dy = (ty - e->y) * 0.35f;
                float mx = 240.0f * dt;
                if (dy > mx) dy = mx; else if (dy < -mx) dy = -mx;
                e->y += dy;
            }
            if (!e->alive) continue;
        } else if (e->behavior == RB4_BEHAVIOR_STATIC ||
                   (e->behavior == RB4_BEHAVIOR_ROLL && !e->patrol &&
                    lv->schema_version >= 73)) {
            {   /* v107: assentamento sem salto (>4px/frame) */
                float ty = enemy_ground_y(g, e) - e->h * 0.5f;
                float dy = (ty - e->y) * 0.35f;
                float mx = 240.0f * dt;
                if (dy > mx) dy = mx; else if (dy < -mx) dy = -mx;
                e->y += dy;
            }
        } else if (e->behavior == RB4_BEHAVIOR_ACH) {
            if (e->patrol) {
                if (enemy_obstacle_blocked(g, e,
                        e->x + e->dir * e->speed * dt))
                    e->dir = -e->dir; /* v165: vira no obstaculo */
                else
                    e->x += e->dir * e->speed * dt;
                if (e->x < e->min_x && e->dir < 0.0f) { e->x = e->min_x; e->dir = 1.0f; }
                if (e->x > e->max_x && e->dir > 0.0f) { e->x = e->max_x; e->dir = -1.0f; }
            }
            {   /* v107: assentamento sem salto (>4px/frame) */
                float ty = enemy_ground_y(g, e) - e->h * 0.5f;
                float dy = (ty - e->y) * 0.35f;
                float mx = 240.0f * dt;
                if (dy > mx) dy = mx; else if (dy < -mx) dy = -mx;
                e->y += dy;
            }
        } else {
            /* RollBox: tombo completo sobre a quina-pivo. */
            float w = e->w, half = w * 0.5f;
            /* v193: borda do apoio (caixa fase 9) vira antes
             * do tombo que cairia dela. */
            if (enemy_edge_turn(g, e)) {
                e->dir = -e->dir;
                e->roll_pivot_x = e->x + e->dir * half;
                e->roll_pause = 0.0f;
            }
            if (e->roll_pause > 0.0f) {
                float alvo_g;
                e->roll_pause -= dt;
                /* v107: assenta no degrau sem teleporte vertical
                 * (fase 11 saltava ate 24,7px num frame). */
                alvo_g = enemy_ground_y(g, e);
                if (alvo_g > e->roll_ground_y + 240.0f * dt)
                    e->roll_ground_y += 240.0f * dt;
                else if (alvo_g < e->roll_ground_y - 240.0f * dt)
                    e->roll_ground_y -= 240.0f * dt;
                else e->roll_ground_y = alvo_g;
                if (fabsf(alvo_g - e->roll_ground_y) > 0.5f &&
                    e->roll_pause < dt) e->roll_pause = dt;
                e->x = e->roll_pivot_x - e->dir * half;
                e->y = e->roll_ground_y - half;
                e->roll_deg = e->roll_base_deg;
            } else if (e->phase == 0.0f && e->max_x > e->min_x &&
                       e->x >= e->min_x - 0.5f &&
                       e->x <= e->max_x + 0.5f &&
                       ((e->dir > 0.0f &&
                         e->x + w > e->max_x + 0.5f &&
                         e->max_x - e->x > 0.5f) ||
                        (e->dir < 0.0f &&
                         e->x - w < e->min_x - 0.5f &&
                         e->x - e->min_x > 0.5f))) {
                /* v178 (frentes A/D, ach da fase 8): faixa que
                 * nao e multiplo do tombo (135 px, tombo 53)
                 * prendia o quadrado num tombo so: o pre-check
                 * da v106 virava antes de cruzar o limite nos
                 * dois sentidos (66 viradas/30 s, visitava so
                 * 3868..3921 de 3817..3952). Agora o resto ate
                 * o limite e deslizado na velocidade da
                 * patrulha (girando proporcional) e ele vira
                 * no limite, patrulhando a faixa inteira.
                 * Obstaculo no resto do caminho vira como
                 * antes (cobertura truncada nao muda). */
                float limite = e->dir > 0.0f ? e->max_x : e->min_x;
                float dist = fabsf(limite - e->x);
                if (square_blocked(g, e, e->x + e->dir * dist)) {
                    e->dir = -e->dir;
                    e->roll_pivot_x = e->x + e->dir * half;
                    e->roll_pause = 0.0f; /* v180: virada sem congelar inclinado */
                } else {
                    float passo = e->speed * dt;
                    float alvo_g;
                    if (passo > dist) passo = dist;
                    e->x += e->dir * passo;
                    e->roll_deg += e->dir * passo / w * 90.0f;
                    e->roll_base_deg = e->roll_deg;
                    e->roll_pivot_x = e->x + e->dir * half;
                    alvo_g = enemy_ground_y(g, e);
                    if (alvo_g > e->roll_ground_y + 240.0f * dt)
                        e->roll_ground_y += 240.0f * dt;
                    else if (alvo_g < e->roll_ground_y - 240.0f * dt)
                        e->roll_ground_y -= 240.0f * dt;
                    else e->roll_ground_y = alvo_g;
                    e->y = e->roll_ground_y - half;
                    if (fabsf(limite - e->x) <= 0.5f) {
                        e->x = limite;
                        e->dir = -e->dir;
                        e->roll_pivot_x = e->x + e->dir * half;
                        e->roll_pause = 0.0f; /* v180: virada sem congelar inclinado */
                    }
                }
            } else {
                float f, ang, rad, ox, oy, cs, sn;
                /* v106: vira antes do tombo que cruzaria a
                 * patrulha (clamp no fim teleportava ate 68px).
                 * v178: so quando ja esta no limite (o resto
                 * ate ele e o deslize acima). */
                if (e->phase == 0.0f && e->max_x > e->min_x &&
                    ((e->dir > 0.0f && e->x + w > e->max_x + 0.5f) ||
                     (e->dir < 0.0f && e->x - w < e->min_x - 0.5f))) {
                    e->dir = -e->dir;
                    e->roll_pivot_x = e->x + e->dir * half;
                }
                /* v230 (Lucas): quadrado lacaio da fase 15
                 * vira ANTES do tombo que entraria no boss
                 * (o check de fim de tombo so via o proximo
                 * depois de ja sobrepor o chefe).
                 * v235 (Lucas fase 2): idem p/ parede de
                 * terreno em qualquer fase -- sem isso a
                 * quina cruzava a parede durante o tombo
                 * final, mesmo com o pouso revertido. */
                /* v241: olhar tambem o meio do tombo -- com
                 * o centro ja encostado na parede, o retangulo
                 * do pouso (x+dir*w) fica alem do segmento da
                 * parede e o check nao via nada: ele tombava
                 * p/ dentro do plato e rolava la dentro. */
                if (e->phase == 0.0f &&
                    ((lv->id == 15 && e->is_minion &&
                      square_blocked(g, e, e->x + e->dir * w)) ||
                     square_blocked_terrain(g, e,
                                            e->x + e->dir * w) ||
                     square_blocked_terrain(g, e,
                                            e->x + e->dir * half))) {
                    e->dir = -e->dir;
                    e->roll_pivot_x = e->x + e->dir * half;
                }
                /* v180 (Lucas: animacao do quadrado estranha
                 * vs original): o original tomba continuo, sem
                 * pausa assentado a cada tombo. A pausa antiga
                 * de 0,07 s foi distribuida pelo ciclo inteiro
                 * (mesma duracao total, mesma velocidade media
                 * aprovada na v179) e a curva virou a do tombo
                 * fisico: mais rapido assentado, mais lento no
                 * equilibrio dos 45 graus, sem o arranque do
                 * zero e o baque no fim da curva antiga. */
                e->phase += dt / (w / e->speed + 0.07f);
                if (e->phase >= 1.0f) {
                    /* v241 (Lucas fase 2, foto no console):
                     * old_x derivado do pivo teleportava o
                     * centro p/ dentro da parede quando a
                     * caixa empurrava o pivo durante o tombo
                     * (pivo andou 66 px, reversao do pouso
                     * jogava o centro a 3057, parede em 3063,
                     * e ele rolava vivo dentro do plato ate
                     * 3166). Reverter e p/ o centro real de
                     * antes do pouso. */
                    float old_x = e->x;
                    float old_base = e->roll_base_deg;
                    e->phase = 0.0f;
                    e->roll_base_deg += e->dir * 90.0f;
                    e->roll_pivot_x += e->dir * w;
                    e->x = e->roll_pivot_x - e->dir * half;
                    {   float alvo_g = enemy_ground_y(g, e);
                        float mx = 240.0f * dt;
                        if (alvo_g > e->roll_ground_y + mx)
                            e->roll_ground_y += mx;
                        else if (alvo_g < e->roll_ground_y - mx)
                            e->roll_ground_y -= mx;
                        else e->roll_ground_y = alvo_g;
                    }
                    e->y = e->roll_ground_y - half;
                    e->roll_deg = e->roll_base_deg;
                    e->roll_pause = 0.0f; /* v180: sem pausa */
                    /* v235 (Lucas: inimigo atravessando a
                     * parede na fase 2): o tombo so era
                     * barrado no PROXIMO passo (check de
                     * fim de tombo olha x+dir*w). Com a
                     * caixa empurrando o pivo durante o
                     * tombo, ele pousava dentro do plato
                     * (centro 3113, parede em 3063) e
                     * patrulhava la dentro. Pouso dentro
                     * de solido nao vale: volta p/ o centro
                     * de partida e vira. Espremido entre
                     * caixa e parede, o square_push esmaga
                     * (regra v38), sem atravessar. */
                    if (square_blocked(g, e, e->x)) {
                        /* v241: se ate o centro de antes do
                         * pouso ja esta dentro do terreno
                         * (caixa empurrou o pivo p/ dentro da
                         * parede durante o tombo), nao ha p/
                         * onde reverter: espremido entre caixa
                         * e parede = esmagado (v38), em vez de
                         * virar e rolar vivo dentro do plato. */
                        if (square_blocked_terrain(g, e, old_x)) {
                            e->x = old_x;
                            square_crush(g, e);
                        } else {
                        e->x = old_x;
                        e->roll_base_deg = old_base;
                        e->roll_deg = old_base;
                        e->dir = -e->dir;
                        e->roll_pivot_x = e->x + e->dir * half;
                        }
                    } else {
                    /* v106: clamp so cruzando de dentro p/ fora;
                     * spawn fora entrando nao teleporta de volta,
                     * e pivot acompanha o clamp. */
                    if (old_x <= e->max_x && e->x > e->max_x) {
                        e->x = e->max_x;
                        e->roll_pivot_x = e->x + e->dir * half;
                    }
                    if (old_x >= e->min_x && e->x < e->min_x) {
                        e->x = e->min_x;
                        e->roll_pivot_x = e->x + e->dir * half;
                    }
                    if ((e->dir > 0.0f && e->x >= e->max_x - 0.5f) ||
                        (e->dir < 0.0f && e->x <= e->min_x + 0.5f) ||
                        square_blocked(g, e, e->x + e->dir * w)) {
                        e->dir = -e->dir;
                        e->roll_pivot_x = e->x + e->dir * half;
                    }
                    }
                } else {
                    float alvo_g;
                    f = e->phase;
                    ang = e->dir * 90.0f *
                        (f + 0.35f * sinf(6.2831853f * f) /
                             6.2831853f);
                    /* v180: assenta o chao durante o tombo
                     * (antes so na pausa removida). */
                    alvo_g = enemy_ground_y(g, e);
                    if (alvo_g > e->roll_ground_y + 240.0f * dt)
                        e->roll_ground_y += 240.0f * dt;
                    else if (alvo_g < e->roll_ground_y - 240.0f * dt)
                        e->roll_ground_y -= 240.0f * dt;
                    else e->roll_ground_y = alvo_g;
                    rad = ang * (float)M_PI / 180.0f;
                    cs = cosf(rad); sn = sinf(rad);
                    ox = -e->dir * half; oy = -half;
                    e->x = e->roll_pivot_x + ox * cs - oy * sn;
                    e->y = e->roll_ground_y + ox * sn + oy * cs;
                    e->roll_deg = e->roll_base_deg + ang;
                }
            }
            if (e->roll_deg >= 360.0f) {
                e->roll_deg -= 360.0f; e->roll_base_deg -= 360.0f;
            }
            if (e->roll_deg < 0.0f) {
                e->roll_deg += 360.0f; e->roll_base_deg += 360.0f;
            }
        }
        if (e->type == RB4_ENEMY_FLY)
            e->y = e->init_y + sinf(g->level_t * 2.2f + e->phase) * 34.0f;
        enemy_carry:
        /* v161 frenteC (auditoria v160, 35/36/43): inimigo em
         * patrulha nao e arrastado pela esteira. Evidencia dos
         * dados: as faixas de patrulha do XML (x1/x2) ficam
         * inteiras dentro da esteira (35: 587-1037 e
         * 1167-1617 dentro de 521-1682; 36: 3779-4469 dentro
         * de 3728-4516; 43: 697-1285 dentro de 646-1332) --
         * desenho de patrulha roteirizada sobre a esteira,
         * que existe p/ o jogador correr contra ela. O modelo
         * anterior somava 225 px/s da esteira contra 82,5 do
         * inimigo e clampava na patrulha (v102): inimigo
         * pinado no limite p/ sempre, metade da patrulha
         * nunca visitada. Sem patrulha, o inimigo continua
         * sendo carregado pela esteira (fisica). Fidelidade
         * residual registrada: nota de video diz cubo
         * "carregado" na 35, mas os quadros mostram cubo
         * tombando sobre a esteira, compativel com patrulha. */
        if (!e->patrol) {
            int ci;
            for (ci = 0; ci < lv->conveyor_count; ci++) {
                Rb4Conveyor *c = &lv->conveyors[ci];
                float lo = c->x1 < c->x2 ? c->x1 : c->x2;
                float hi = c->x1 < c->x2 ? c->x2 : c->x1;
                if (!conveyor_on(g, c)) continue;
                if (e->x < lo || e->x > hi) continue;
                if (fabsf((e->y + e->h * 0.5f) - c->y1) < 42.0f) {
                    e->x += c->speed * dt;
                    e->roll_pivot_x += c->speed * dt;
                }
            }
        }
        /* v104: estatico/bomba sem patrulha apoiado em prancha/
         * lift/cabine acompanha o corpo (bomba da 39 flutuava). */
        if (e->alive && (e->behavior == RB4_BEHAVIOR_STATIC ||
            ((e->behavior == RB4_BEHAVIOR_BOMB ||
              e->behavior == RB4_BEHAVIOR_ROLL) && !e->patrol))) {
            /* v107: cubo sem patrulha acompanha a prancha (33
             * bobava ~30px alternando superficie). */
            int bi;
            for (bi = 0; bi < lv->body_count; bi++) {
                Rb4Body *b = &lv->bodies[bi];
                float hw, hh;
                if (b->sensor || b->dynamic != 2) continue;
                if (strncmp(b->name, "plank", 5) != 0 &&
                    strncmp(b->name, "cabine", 6) != 0 &&
                    strncmp(b->name, "gapPlat", 7) != 0 &&
                    strncmp(b->name, "plat", 4) != 0 &&
                    strcmp(b->name, "lift") != 0) continue;
                body_half_g(g, b, &hw, &hh);
                if (e->init_x < b->init_x - hw ||
                    e->init_x > b->init_x + hw) continue;
                /* v226: hh inclinado crescia com a bascula
                 * e o carry desligava com tilt >1 grau,
                 * deixando o Boombox flutuando p/ tras. */
                if (fabsf((e->init_y + e->h * 0.5f) -
                          (b->init_y - b->h * 0.5f)) > 24.0f)
                    continue;
                /* v226 (Lucas video v225): carry so com o
                 * inimigo SOBRE a prancha. Antes o pino em
                 * y seguia a prancha mesmo depois de ele
                 * sair dela perseguindo: voava sobre o vao
                 * e atravessava a parede como PNG. Fora da
                 * prancha quem manda e a gravidade. */
                if (e->x < b->x - hw - 6.0f ||
                    e->x > b->x + hw + 6.0f) continue;
                if (fabsf((e->y + e->h * 0.5f) -
                          (b->y - b->h * 0.5f)) > 42.0f)
                    continue;
                if (e->fuse_t > 0.0f) {
                    /* v225 (fase 39): com fusivel aceso ela
                     * persegue; o carry absoluto apagava a
                     * perseguicao e ela ia embora com a
                     * prancha. So o delta da prancha soma. */
                    e->x += b->x - b->prev_x;
                    e->y = e->init_y + (b->y - b->init_y);
                } else {
                    e->x = e->init_x + (b->x - b->init_x);
                    e->y = e->init_y + (b->y - b->init_y);
                }
                break;
            }
        }
        enemy_collide:
        collide_square_pushers(g, e);
        if (!e->alive) {
            if (e->squash_t > 0.0f) e->squash_t -= dt;
            continue;
        }
        if (circle_rect_overlap(g->px, g->py, r * 0.92f,
                                e->x - e->w * 0.5f, e->y - e->h * 0.5f,
                                e->w, e->h)) {
            /* v251 (Lucas: jogador nao esta levando dano
             * do inimigo): a pisada de vy baixo (v106) so
             * olhava a altura: andando na ladeira/plataforma
             * acima do centro do inimigo e encostando na
             * lateral dele, contava pisada, o inimigo morria
             * e o jogador nao levava dano. Vy baixo agora
             * exige o centro da bolinha sobre o topo; a
             * pisada caindo (vy alto, pulo sobre o inimigo)
             * continua como era, inclusive na quina. */
            int sobre_topo = fabsf(g->px - e->x) <=
                             e->w * 0.5f + r * 0.35f;
            int stomp = ((g->vy * g->gravity_dir > 70.0f &&
                        (g->py - e->y) * g->gravity_dir <
                            -e->h * 0.18f) ||
                        /* v106+v251: vy baixo so sobre o topo */
                        (sobre_topo &&
                         g->vy * g->gravity_dir > -50.0f &&
                         (g->py - e->y) * g->gravity_dir <
                             -e->h * 0.38f)) &&
                        e->type != RB4_ENEMY_SPIKY;
            if (e->behavior == RB4_BEHAVIOR_ALIEN && stomp) {
                /* v81: alien invencivel a pisada (guias do
                 * original): quica sem matar; so morre sozinho
                 * apos os 2 tiros. Lateral continua letal. */
                g->vy = -lv->jump_velocity * 0.78f *
                        g->gravity_dir;
                g->grounded = 0;
                if (g->invuln_t < 0.6f) g->invuln_t = 0.6f;
                /* v105: quique no alien nao e esmagamento. */
                g->audio_events |= RB4_SFX_HELMET;
            } else if (e->behavior == RB4_BEHAVIOR_BOMB ||
                e->behavior == RB4_BEHAVIOR_BOOM) {
                /* v216 (Lucas): nao pode pisar em cima do
                 * Boombox -- pisou, explode na hora. Lateral
                 * no bomb continua letal (v81); no chefe 45
                 * lateral tira 1 coracao (v208). Boom do
                 * mundo 5 segue como estava. */
                if (e->behavior == RB4_BEHAVIOR_BOMB && stomp) {
                    float ex = e->x, ey = e->y;
                    float rad = e->explode_radius > 0.0f
                                    ? e->explode_radius : 90.0f;
                    enemy_defeated_ex(g, e, 0);
                    explode_at(g, ex, ey, rad);
                    if (g->state != RB4_STATE_JOGANDO) return;
                    continue;
                }
                if (lv->id == 45 && lv->boss.present &&
                    lv->boss.phase == 2 &&
                    e->type == RB4_ENEMY_BOMB) {
                    /* contato lateral: viu a bolinha */
                    if (e->fuse_t <= 0.0f) {
                        e->state = 1;
                        e->dir = g->px >= e->x ? 1.0f : -1.0f;
                        e->speed = 2.0f * (e->speed0 > 0.0f
                                           ? e->speed0 : 100.0f);
                        e->fuse_t = 4.0f;
                        /* v220 (Lucas): sem grito, so bip. */
                        g->audio_events |= RB4_SFX_BOOM_BEEP;
                    }
                    if (g->invuln_t <= 0.0f) {
                        damage_player(g, g->px < e->x ? -1.0f
                                                      : 1.0f);
                        if (g->state != RB4_STATE_JOGANDO)
                            return;
                    }
                } else if (stomp) {
                    /* boom mundo 5: pisar acende o fusivel */
                    if (e->fuse_t <= 0.0f) {
                        e->fuse_t = e->fuse > 0.0f ? e->fuse
                                                   : 0.8f;
                        g->audio_events |= RB4_SFX_BOOM_ANGRY;
                    }
                    g->vy = -lv->jump_velocity * 0.78f *
                            g->gravity_dir;
                    g->grounded = 0;
                    if (g->invuln_t < e->fuse_t + 0.35f)
                        g->invuln_t = e->fuse_t + 0.35f;
                } else if (e->behavior == RB4_BEHAVIOR_BOMB &&
                           g->invuln_t <= 0.0f) {
                    instant_death(g);
                    if (g->state != RB4_STATE_JOGANDO) return;
                } else {
                    damage_player(g, g->px < e->x ? -1.0f : 1.0f);
                    if (g->state != RB4_STATE_JOGANDO) return;
                }
            } else if (stomp && (e->stompable || e->sprite < 0 ||
                                 lv->schema_version < 73)) {
                e->hp--;
                g->vy = -lv->jump_velocity * 0.78f * g->gravity_dir;
                g->grounded = 0;
                /* v82/v145: qualquer pisada valida da a mesma
                 * janela curta do alien/bomb: sem ela o contato
                 * seguinte (2o inimigo sobreposto, ex. lacaios
                 * em pares da fase 15) virava lateral e
                 * machucava, mesmo matando o primeiro. */
                if (g->invuln_t < 0.6f)
                    g->invuln_t = 0.6f;
                /* v107: som de morte so quando morre; 1a pisada
                 * em ram/ninja 2HP tocava box_boom com ele vivo. */
                if (e->hp > 0 &&
                    (e->behavior == RB4_BEHAVIOR_NINJA ||
                     e->type == RB4_ENEMY_NINJA))
                    g->audio_events |= RB4_SFX_HELMET; /* v107 1a pisada */
                if (e->hp <= 0) {
                    /* v169/v204: um so box_boom audivel --
                     * pisada.pcm e inimigo-morte.pcm sao a
                     * mesma onda; enemy_defeated emite
                     * STOMP+ENEMY_DEATH e o mixer coalesce. */
                    if (e->behavior == RB4_BEHAVIOR_NINJA ||
                        e->type == RB4_ENEMY_NINJA)
                        g->audio_events |= RB4_SFX_NINJA;
                }
                if (e->behavior == RB4_BEHAVIOR_RAM && e->hp == 1) {
                    g->audio_events |= RB4_SFX_HELMET;
                    /* Perde o capacete: vira RollBox. */
                    e->behavior = RB4_BEHAVIOR_ROLL;
                    if (e->sprite2 >= 0) {
                        e->sprite = e->sprite2;
                        e->draw_w = e->draw_w2;
                        e->draw_h = e->draw_h2;
                    }
                    e->speed = 121.014f; /* v179: vira roll, -10% */
                    e->state = 0;
                    e->roll_pivot_x = e->x + e->dir * e->w * 0.5f;
                    e->roll_ground_y = e->y + e->h * 0.5f;
                    e->roll_deg = e->roll_base_deg = 0.0f;
                    e->phase = 0.0f;
                }
                if (e->hp <= 0) enemy_defeated(g, e);
            } else if (e->behavior == RB4_BEHAVIOR_ALIEN) {
                instant_death(g);
                if (g->state != RB4_STATE_JOGANDO) return;
            } else if (g->invuln_t > 0.0f &&
                       e->type != RB4_ENEMY_SPIKY &&
                       (g->py - e->y) * g->gravity_dir <
                           -e->h * 0.18f) {
                /* v119: contato por cima invulneravel quica,
                 * sem o teleporte lateral da v118 (saltava
                 * ~49 px p/ a borda, podendo nascer na parede). */
                g->vy = -lv->jump_velocity * 0.78f *
                        g->gravity_dir;
                g->grounded = 0;
            } else {
                /* v118: invulneravel nao atravessa o inimigo. */
                float lado = g->px < e->x ? -1.0f : 1.0f;
                if (g->invuln_t > 0.0f)
                    g->px = e->x + lado * (e->w * 0.5f + r * 0.92f);
                damage_player(g, lado);
                if (g->state != RB4_STATE_JOGANDO) return; /* v139 */
            }
        }
    }

    /* Molas */
    for (i = 0; i < lv->spring_count; i++) {
        Rb4Spring *sp = &lv->springs[i];
        if (sp->anim_t > 0.0f) sp->anim_t -= dt;
        if (sp->body_idx >= 0 && sp->body_idx < lv->body_count) {
            /* v161: jumper dinamico (14) acompanha o corpo e
             * nao dispara como mola estatica. */
            Rb4Body *b = &lv->bodies[sp->body_idx];
            sp->x = b->x; sp->y = b->y; sp->angle = b->angle;
            continue;
        }
        /* v178 (frente C bug 1): o teste antigo exigia o
         * centro da mola abaixo do centro do jogador; na
         * fase 11 o centro da cunha (y492) fica acima do
         * jogador no chao (y~549) e ela nao disparava pelo
         * chao, so pulando. Vale a base da cunha: centro do
         * jogador nao pode estar mais de r/2 abaixo dela
         * (chegar por baixo nao dispara). */
        if (g->vy * g->gravity_dir >= -120.0f &&
            (sp->y + sp->h * 0.5f + r * 0.5f - g->py) *
                g->gravity_dir > 0.0f &&
            circle_rect_overlap(g->px, g->py, r,
                                sp->x - sp->w * 0.5f, sp->y - sp->h * 0.5f,
                                sp->w, sp->h)) {
            g->vy = -sp->power * g->gravity_dir;
            g->grounded = 0;
            sp->anim_t = 0.28f;
            g->audio_events |= RB4_SFX_SPRING;
        }
    }

    /* Checkpoints (bandeira vermelha) */
    for (i = 0; i < lv->checkpoint_count; i++) {
        Rb4Checkpoint *c = &lv->checkpoints[i];
        if (!c->active && fabsf(g->px - c->x) < 52.0f &&
            fabsf(g->py - (c->y - 60.0f * g->gravity_dir)) < 90.0f && /* v113: nao ativa atraves de piso/teto */
            /* v107: voltar a checkpoint antigo nao rebaixa o
             * respawn (so avanca na ordem da fase). */
            (g->checkpoint_x == 0.0f || c->x >= g->checkpoint_x)) {
            int j;
            for (j = 0; j < lv->checkpoint_count; j++)
                lv->checkpoints[j].active = 0;
            c->active = 1;
            g->respawn_x = c->x;
            g->respawn_gravity = g->gravity_dir; /* v128 */
            g->respawn_y = c->y - (r + 4.0f) * g->gravity_dir;
            /* v102: respawn assentado no chao sob a bandeira
             * (13/24 nascia no ar e caia ~150 px).
             * v128: invertido (57/58), assenta na face inferior
             * da laje (maior y da faixa), nao em cima dela. */
            {
                float surf;
                if (g->gravity_dir > 0.0f) {
                    if (rb4_terrain_surface_y(g, c->x, c->y - 40.0f,
                                              c->y + 320.0f, &surf) &&
                        surf >= c->y - 12.0f) /* v108: 29 pop */
                        g->respawn_y = surf - r - 2.0f;
                } else {
                    /* centro de ativacao invertido e c->y+60:
                     * renascer ali cai para cima ate a laje sem
                     * nascer dentro dela (surf+r nascia embutido
                     * na 57 e a colisao ejetava para baixo). */
                    g->respawn_y = c->y + 60.0f;
                    if (terrain_ceiling_y(g, c->x, c->y - 320.0f,
                                          c->y + 40.0f, &surf) &&
                        surf + r + 2.0f > g->respawn_y)
                        g->respawn_y = surf + r + 2.0f;
                }
            }
            /* v81: sem parede invisivel atras do checkpoint
             * (sem evidencia no original; impedia voltar por
             * estrela). checkpoint_x fica so como registro. */
            g->checkpoint_locked = 0;
            g->checkpoint_x = c->x;
            g->audio_events |= RB4_SFX_CHECKPOINT;
        }
    }

    /* Coracoes de vida */
    for (i = 0; i < lv->heart_count; i++) {
        Rb4Heart *h = &lv->hearts[i];
        float dx, dy;
        if (h->taken) continue;
        dx = g->px - h->x;
        dy = g->py - h->y;
        if (dx * dx + dy * dy < 48.0f * 48.0f) {
            h->taken = 1;
            if (g->lives < RB4_MAX_LIVES) g->lives++;
            g->audio_events |= RB4_SFX_HEART;
        }
    }

    /* Botoes e portoes */
    for (i = 0; i < lv->switch_count; i++) {
        Rb4Switch *sw = &lv->switches[i];
        int j;
        if (!sw->pressed && fabsf(g->px - sw->x) < 48.0f &&
            fabsf((g->py + r) - sw->y) < 46.0f) {
            sw->pressed = 1;
            g->audio_events |= RB4_SFX_SWITCH;
            for (j = 0; j < lv->gate_count; j++)
                if (lv->gates[j].id == sw->id) lv->gates[j].open = 1;
        }
    }
    for (i = 0; i < lv->gate_count; i++) {
        Rb4Gate *gt = &lv->gates[i];
        if (gt->open && gt->open_anim < 1.0f) {
            gt->open_anim += dt * 1.6f;
            if (gt->open_anim > 1.0f) gt->open_anim = 1.0f;
        }
    }

    /* Perigos: espinhos/lava fixos, serra/prensa moveis, laser
     * intermitente. v75: proximidade da serra (medo + som). */
    g->saw_near = 0.0f;
    for (i = 0; i < lv->hazard_count; i++) {
        Rb4Hazard *h = &lv->hazards[i];
        float t = h->period > 0.1f
                      ? pingpong01(g->level_t / h->period + h->phase)
                      : 0.0f;
        int active = 1;
        if (h->type == RB4_HAZARD_SAW && lv->id == 30 &&
            lv->boss.present && lv->boss.phase != 0) {
            /* v155: no video as serras do chefe 30 somem apos
             * a primeira fase; fora da arena, sem dano/som. */
            h->cx = -500.0f; h->cy = -500.0f;
            h->x = h->cx - h->w * 0.5f;
            h->y = h->cy - h->h * 0.5f;
        } else if (h->type == RB4_HAZARD_SAW && lv->schema_version >= 73) {
            /* v75: posicao/direcao proprias a partir do x/phase
             * do XML; fora da faixa entra nela, dentro rebate. */
            if (h->dir == 0.0f) h->dir = h->init_dir;
            /* v234 (varredura): clamp ao CRUZAR a borda de
             * dentro. O clamp antigo exigia init_cx dentro
             * da faixa; as serras das fases 18/24 nascem
             * 7-8 px fora (cx do XML > maxX) e a cada volta
             * passavam ~3,7 px alem do max_x antes de virar.
             * Nascida fora e entrando (chefe 30) segue sem
             * teleporte: so clampa quem estava dentro. */
            { float cx_antes = h->cx;
            h->cx += h->dir * h->speed * dt;
            if (h->cx <= h->min_x && h->dir < 0.0f &&
                cx_antes >= h->min_x) {
                h->cx = h->min_x; h->dir = 1.0f;
            } else if (h->cx >= h->max_x && h->dir > 0.0f &&
                       cx_antes <= h->max_x) {
                h->cx = h->max_x; h->dir = -1.0f;
            } else if (h->cx < h->min_x && h->dir < 0.0f) {
                h->dir = 1.0f; /* nasceu fora: entra na faixa */
            } else if (h->cx > h->max_x && h->dir > 0.0f) {
                h->dir = -1.0f;
            }
            }
            h->x = h->cx - h->w * 0.5f;
            h->y = h->cy - h->h * 0.5f;
        } else {
            h->x = h->init_x + h->dx * t;
            h->y = h->init_y + h->dy * t;
            h->cx = h->init_cx + h->dx * t;
            h->cy = h->init_cy + h->dy * t;
        }
        if (h->spin) {
            h->angle += dt * 540.0f;
            if (h->angle >= 360.0f) h->angle -= 360.0f; /* v105 */
        }
        if (h->type == RB4_HAZARD_SAW) {
            float dx = g->px - h->cx, dy = g->py - h->cy;
            float d = sqrtf(dx * dx + dy * dy);
            float near = 1.0f - d / 360.0f;
            if (near > g->saw_near) g->saw_near = near;
        }
        if (h->type == RB4_HAZARD_LASER) {
            float f = h->period > 0.1f
                          ? (g->level_t / h->period + h->phase) : 0.0f;
            f -= floorf(f);
            active = f < h->duty;
        }
        /* v105: fixture da serra no XML e circulo r=75; o
         * retangulo matava no canto vazio (17/18/22/24). */
        if (active &&
            (h->type == RB4_HAZARD_SAW
                 ? ((g->px - h->cx) * (g->px - h->cx) +
                    (g->py - h->cy) * (g->py - h->cy) <
                    (75.0f + r * 0.8f) * (75.0f + r * 0.8f))
                 : circle_rect_overlap(g->px, g->py, r * 0.8f,
                                h->x + 5.0f, h->y + 5.0f,
                                h->w - 10.0f, h->h - 10.0f))) {
            if (h->type == RB4_HAZARD_WATER) {
                /* Agua (v242, Lucas): perde 1 vida e volta
                 * ao checkpoint, apos afogar (v75). */
                /* v139: janela segura de spawn/respawn vale
                 * p/ agua como p/ serra/precipicio. */
                /* v167: apoiado (caixa/plataforma/corpo) nao
                 * afoga, mesmo com o circulo tocando a agua
                 * (fases 9/12: apoio mergulha sob a superficie
                 * e o jogador em cima morria; lago intransponivel). */
                if (g->drown_t <= 0.0f && g->spawn_invuln_t <= 0.0f &&
                    !water_support_safe(g, h->y)) {
                    g->drown_t = 0.65f; /* v82: sem nadar */
                    g->saw_near = 0.0f; /* v193 */
                    g->conveyor_near = 0.0f;
                    g->abyss_face = 0;
                    g->death_kind = RB4_DEATH_WATER;
                    ensure_sprite(g, "rb4-morte-agua-0", 120, 120);
                    g->drown_surface_y = h->y;
                    g->audio_events |= RB4_SFX_WATER |
                                       RB4_SFX_DROWN;
                }
            } else if (h->type == RB4_HAZARD_SAW) {
                /* Serra: morte imediata + anjo (v165). Contato
                 * = ponto da serra mais perto da bolinha. */
                float dx = g->px - h->cx, dy = g->py - h->cy;
                float d = sqrtf(dx * dx + dy * dy);
                float cxp = d > 1.0f ? h->cx + dx / d * 75.0f : h->cx;
                float cyp = d > 1.0f ? h->cy + dy / d * 75.0f : h->cy;
                instant_death_kind(g, RB4_DEATH_SAW, cxp, cyp);
                if (g->state != RB4_STATE_JOGANDO) return;
            } else if (h->type == RB4_HAZARD_LASER) {
                /* v165 (Lucas): laser mata imediatamente. */
                instant_death_kind(g, RB4_DEATH_LASER, g->px, g->py);
                if (g->state != RB4_STATE_JOGANDO) return;
            } else {
                damage_player(g, g->px < h->x + h->w * 0.5f
                                     ? -1.0f : 1.0f);
                if (g->state != RB4_STATE_JOGANDO) return; /* v139 */
            }
        }
    }

    g->conveyor_near = 0.0f; /* v133 som da esteira */
    /* Esteiras: movem jogador, caixas, pedras e corpos. */
    {
        int on_conv = 0;
        float conv_speed = 0.0f;
    for (i = 0; i < lv->conveyor_count; i++) {
        Rb4Conveyor *c = &lv->conveyors[i];
        float lo = c->x1 < c->x2 ? c->x1 : c->x2;
        float hi = c->x1 < c->x2 ? c->x2 : c->x1;
        int j;
        c->on = conveyor_on(g, c);
        if (c->on) { /* v133: loop conveer original por proximidade */
            float ex = c->x2 - c->x1, ey = c->y2 - c->y1;
            float len2 = ex * ex + ey * ey;
            float tt = len2 > 0.0f
                ? ((g->px - c->x1) * ex + (g->py - c->y1) * ey) / len2
                : 0.0f;
            float qx, qy, dd, near;
            if (tt < 0.0f) tt = 0.0f; else if (tt > 1.0f) tt = 1.0f;
            qx = g->px - (c->x1 + ex * tt);
            qy = g->py - (c->y1 + ey * tt);
            dd = sqrtf(qx * qx + qy * qy);
            near = 1.0f - dd / 520.0f;
            if (near > g->conveyor_near) g->conveyor_near = near;
        }
        if (c->on) /* v126: roda acumula, sem salto liga/desliga */
            c->wheel_angle = fmodf(c->wheel_angle +
                c->speed * dt / 33.0f * 57.2958f, 360.0f); /* v127 */
        if (!c->on) continue;
        if (g->grounded && g->px >= lo && g->px <= hi) {
            float sy = c->y1 + (c->y2 - c->y1) *
                       ((g->px - c->x1) / (c->x2 - c->x1));
            if (fabsf((g->py + r) - sy) < 30.0f) {
                g->px += c->speed * dt;
                on_conv = 1;
                conv_speed = c->speed;
            }
        }
        for (j = 0; j < lv->crate_count; j++) {
            Rb4Crate *cr = &lv->crates[j];
            float cx = cr->x + cr->w * 0.5f;
            if (cx >= lo && cx <= hi &&
                fabsf((cr->y + cr->h) - c->y1) < 36.0f)
                cr->x += c->speed * dt;
        }
        for (j = 0; j < lv->special_count; j++) {
            Rb4Special *sp = &lv->specials[j];
            if (sp->type != RB4_SPECIAL_BOULDER) continue;
            if (sp->x >= lo && sp->x <= hi &&
                fabsf((sp->y + sp->r) - c->y1) < 40.0f)
                sp->x += c->speed * dt;
        }
        for (j = 0; j < lv->body_count; j++) {
            Rb4Body *b = &lv->bodies[j];
            float hw, hh;
            if (b->dynamic != 2 || b->sensor) continue;
            body_half_g(g, b, &hw, &hh);
            if (b->x >= lo && b->x <= hi &&
                fabsf((b->y + hh) - c->y1) < 40.0f)
                b->x += c->speed * dt;
        }
    }

    /* v81: sair da esteira carrega o embalo (atrito original),
     * em vez de a velocidade sumir na borda.
     * v167 (fase 34): o vao apos a esteira (898->1826, pouso
     * 111px abaixo) foi desenhado p/ corrida original 730 +
     * esteira 225 = 955 px/s; o port entrega corrida 656
     * (fator 0,8988 do Lucas) + boost 0,9x = 859 e o salto
     * bate na parede abaixo do topo (0/12 na varredura).
     * Boost integral da esteira + compensacao da diferenca
     * do fator de corrida, proporcional a corrida atual e
     * no sentido dela: correndo a favor, 656+225+74=955
     * (original); contra a esteira, 656-225+74=505
     * (original); parado sobre ela, so a velocidade da
     * esteira. Sensacao geral de corrida nao muda. */
    if (on_conv) {
        g->conveyor_boost = conv_speed;
    } else if (g->conveyor_boost != 0.0f) {
        float frac = lv->max_speed > 1.0f
                         ? fabsf(g->vx) / lv->max_speed : 0.0f;
        float comp;
        if (frac > 1.0f) frac = 1.0f;
        comp = lv->max_speed / RB4_RUN_SPEED_FACTOR -
               lv->max_speed;
        {
            float ganho = g->conveyor_boost +
                (g->vx > 0.0f ? comp : g->vx < 0.0f ? -comp
                                                     : 0.0f) * frac;
            /* Sem acumular quicando na esteira: teto no
             * total original (corrida + esteira). */
            float teto = lv->max_speed +
                         fabsf(g->conveyor_boost) + comp;
            if (ganho > 0.0f && g->vx + ganho > teto &&
                g->vx > 0.0f)
                ganho = teto - g->vx > 0.0f ? teto - g->vx : 0.0f;
            if (ganho < 0.0f && g->vx + ganho < -teto &&
                g->vx < 0.0f)
                ganho = -teto - g->vx < 0.0f ? -teto - g->vx : 0.0f;
            g->vx += ganho;
        }
        g->conveyor_boost = 0.0f;
    }
    }

    /* Chefes v73: 6 HP, so acerta cansado (olhos amarelos,
     * state 2); 3 acertos -> lacaios/perigo (phase 1) -> 3
     * finais (phase 2). Padroes por mundo; sem teleporte. */
    if (lv->boss.present && !lv->boss.defeated) {
        Rb4Boss *b = &lv->boss;
        int world = (lv->id - 1) / 15 + 1;
        float spd = b->speed * (b->phase == 2 ? 1.35f : 1.0f);
        if (b->hurt_t > 0.0f) b->hurt_t -= dt;
        /* v218/v224 (Lucas): as laminas ao redor do boss
         * giram rapidas (20 quadros/s) e SEMPRE, mesmo
         * com ele parado, cansado ou esperando a bomba. */
        if (world == 3)
            b->saw_t += dt;
        if (g->boss_intro_t > 0) {
            float alvo = clampf(b->init_x, b->min_x, b->max_x);
            /* v207 chefe 45: volta pelo lado do ciclo atual
             * (fase A alterna a cada pisada; fase C hp=2 e o
             * canto esquerdo). */
            if (world == 3 && b->phase == 0)
                alvo = (b->hp & 1) ? b->min_x : b->max_x;
            else if (world == 3 && b->phase == 2)
                alvo = b->hp == 2 ? b->min_x : b->max_x;
            float passo = 280.0f * dt;
            g->boss_intro_t--;
            if (b->x > alvo + passo) { b->x -= passo;
                b->angle -= passo * (world == 3 ? 0.9f
                                                : 57.2958f / 89.0f); }
            else if (b->x < alvo - passo) { b->x += passo;
                b->angle += passo * (world == 3 ? 0.9f
                                                : 57.2958f / 89.0f); }
            else { b->x = alvo; /* v108: entra rolando, nao deslizando */
                if (world == 3) b->angle = 0.0f; }
            b->dir = g->px < b->x ? -1.0f : 1.0f;
            /* v118: chefe solido tambem na intro (atravessava
             * e acampava atras dele com a invuln de spawn).
             * v119: por cima quica na superficie, sem afundar
             * ate o limiar lateral e ser ejetado p/ tras. */
            if (circle_rect_overlap(g->px, g->py, r * 0.92f,
                                    b->x - b->w * 0.5f,
                                    b->y - b->h * 0.5f, b->w, b->h)) {
                if ((g->py - b->y) * g->gravity_dir <
                    -b->h * 0.22f) {
                    g->py = b->y - (b->h * 0.5f + r * 0.92f) *
                                       g->gravity_dir;
                    g->vy = -620.0f * g->gravity_dir;
                    g->grounded = 0;
                    if (g->invuln_t < 0.5f) g->invuln_t = 0.5f;
                } else {
                    float lado = g->px < b->x ? -1.0f : 1.0f;
                    g->px = b->x + lado * (b->w * 0.5f + r * 0.92f);
                }
            }
        } else if (b->phase == 3) {
            /* v98 resgate 75: chefe sumiu, gaiola desce. */
            b->action_t += dt;
            if (g->boss_keys_have >= 3) {
                int cena;
                b->defeated = 1;
                cena = cena_boss_da_fase(lv->id);
                if (cena >= 0) { finish_level(g); cena_iniciar(g, cena, 0, 2); } /* v103: salva antes da cena */
                else finish_level(g);
            }
        } else {
            b->state_t += dt;
            b->action_t += dt;
            if (b->phase == 1 && world == 3) {
                /* v98 ato B da 45: chefe fora de cena ~24 s,
                 * so prensas; depois ato C com robos-bomba. */
                /* v207: sai pelo lado onde levou a 3a pisada;
                 * padroes comecam 3,4 s depois dela e o chefe
                 * volta 24 s depois (video do Lucas). */
                if (b->x > -270.0f && b->x < 1230.0f) {
                    float dir = b->x < 480.0f ? -1.0f : 1.0f;
                    b->dir = dir;
                    /* v215 (Lucas): corrida de saida 10%
                     * mais lenta (420 -> 378 px/s). */
                    b->x += dir * 378.0f * dt;
                    /* v214: gira p/ a parede e some, sem
                     * balanco lateral (0,675 grau/px). */
                    b->angle += dir * 378.0f * dt * 0.675f;
                }
                if (b->state_t > 24.0f) {
                    b->phase = 2; b->state = 0;
                    b->minions_spawned = 1; /* v99: destrava bomba */
                    b->state_t = 0.0f; b->action_t = 0.0f;
                    b->shots_left = 0; /* v209: volta pelo lado */
                    b->x = 1110.0f; b->y = b->ground_y;
                    b->dir = -1.0f;
                    /* v214: reaparece na outra parede ja
                     * girado p/ tombar 270 graus ate o canto. */
                    b->angle = 270.0f; b->vy = 0.0f;
                }
            } else if (b->phase == 1 && world == 4) {
                /* v123 chefe 60 (video): ~27 s de varredura com
                 * 2 lasers verticais enquadrando o jogador
                 * (+-99 px, seguindo com atraso); chefe fora. */
                int j, lado = 0;
                b->x += ((b->min_x - 420.0f) - b->x) * 0.04f;
                for (j = 0; j < lv->sensor_count; j++) {
                    Rb4Sensor *sn = &lv->sensors[j];
                    float alvo;
                    if (sn->kind != RB4_SENSOR_LASER ||
                        sn->aux <= 0.5f) continue;
                    if (sn->vx == 0.0f && sn->vy == 0.0f) {
                        sn->vx = sn->x; sn->vy = 1.0f;
                    }
                    alvo = g->px + (lado == 0 ? -99.0f : 99.0f);
                    if (b->state_t > 24.0f)
                        alvo = sn->vx;
                    sn->x += (alvo - sn->x) * (1.0f - expf(-2.2f * dt));
                    sn->x2 = sn->x;
                    lado++;
                }
                if (b->state_t > 27.0f) {
                    for (j = 0; j < lv->sensor_count; j++) {
                        Rb4Sensor *sn = &lv->sensors[j];
                        if (sn->kind == RB4_SENSOR_LASER &&
                            sn->aux > 0.5f && sn->vy != 0.0f) {
                            sn->x = sn->x2 = sn->vx;
                            sn->vx = sn->vy = 0.0f;
                        }
                    }
                    b->phase = 2; b->state = 0;
                    b->state_t = 0.0f; b->action_t = 0.0f;
                    b->x = b->max_x;
                    b->y = (g->gravity_dir < 0.0f)
                               ? b->ground_y - 330.0f : b->ground_y;
                }
            } else if (b->phase == 1 && world == 1) {
                /* v229 chefe 15 (video original, linha do
                 * tempo): com 3 coracoes muda o padrao --
                 * pausa vermelha ~1 s, pulo alto vertical no
                 * lugar (~1,2 s no ar, boss_jump/boom), espera
                 * de olhos vermelhos na parede e lacaios caem
                 * ~0,8 s apos aterrissar: 1 quadrado, depois
                 * 2 quadrados, depois 2 Minotauros, sempre
                 * x=255/705. Matar a onda acorda: investida
                 * rolante p/ a outra parede e repete. Apos os
                 * Minotauros, fase final de pisadas. Estados:
                 * 1 investida, 3 pausa, 4 pulo alto, 5 espera. */
                float alvo_a = floorf(b->angle / 360.0f +
                                      0.5f) * 360.0f;
                if (b->state == 3) {
                    b->y = b->ground_y; b->vy = 0.0f;
                    b->angle += (alvo_a - b->angle) * 0.2f;
                    /* v230: grrr aos 0,75 s da pisada e pulo
                     * 1,0 s depois do grrr (video original:
                     * 17,21 dano, 17,96 grrr, 18,96 jump,
                     * 20,22 boom). minions_spawned = flag do
                     * grrr aqui; a aterrissagem zera p/ a
                     * onda. */
                    if (!b->minions_spawned &&
                        b->state_t > 0.75f) {
                        b->minions_spawned = 1;
                        g->audio_events |= RB4_SFX_BOSS_GRRR;
                    }
                    if (b->state_t > 1.75f) {
                        b->state = 4; b->state_t = 0.0f;
                        /* v230: voo de 1,26 s como no video
                         * (jump 18,96 -> boom 20,22); -710
                         * dava 0,92 s e o boom caia cedo. */
                        b->vy = -960.0f;
                        g->audio_events |= RB4_SFX_BOSS_JUMP;
                    }
                } else if (b->state == 4) {
                    b->vy += lv->gravity * 0.85f * dt;
                    b->y += b->vy * dt;
                    b->angle += (alvo_a - b->angle) * 0.2f;
                    if (b->vy > 0.0f && b->y >= b->ground_y) {
                        b->y = b->ground_y; b->vy = 0.0f;
                        b->state = 5; b->state_t = 0.0f;
                        b->action_t = 0.0f;
                        b->minions_spawned = 0;
                        g->audio_events |=
                            RB4_SFX_BOSS_JUMP_BOOM;
                    }
                } else if (b->state == 5) {
                    int alive_minions = 0, j;
                    b->y = b->ground_y; b->vy = 0.0f;
                    b->angle += (alvo_a - b->angle) * 0.2f;
                    if (!b->minions_spawned &&
                        b->action_t > 0.8f) {
                        b->minions_spawned = 1;
                        for (j = 0; j < lv->enemy_count; j++) {
                            Rb4Enemy *e = &lv->enemies[j];
                            int quer = e->is_minion &&
                                ((b->shots_left == 1 &&
                                  e->behavior0 ==
                                      RB4_BEHAVIOR_ROLL &&
                                  e->init_x > 480.0f) ||
                                 (b->shots_left == 2 &&
                                  e->behavior0 ==
                                      RB4_BEHAVIOR_ROLL) ||
                                 (b->shots_left >= 3 &&
                                  e->behavior0 ==
                                      RB4_BEHAVIOR_RAM));
                            if (!quer) continue;
                            e->alive = 1; e->dropped = 0;
                            e->x = e->init_x;
                            e->y = e->spawn_y; e->vy = 0.0f;
                            e->hp = e->hp_max;
                            e->behavior = e->behavior0;
                            e->sprite = e->sprite0;
                            e->draw_w = e->draw_w0;
                            e->draw_h = e->draw_h0;
                            e->dir = e->init_dir;
                            e->state = 0; e->t = 0.0f;
                            e->roll_deg = 0.0f;
                            e->squash_t = 0.0f;
                        }
                    }
                    for (j = 0; j < lv->enemy_count; j++)
                        if (lv->enemies[j].alive &&
                            lv->enemies[j].is_minion)
                            alive_minions++;
                    if (b->minions_spawned &&
                        alive_minions == 0 &&
                        b->state_t > 1.0f) {
                        if (b->shots_left >= 3) {
                            b->phase = 2; b->state = 0;
                            b->state_t = 0.0f;
                        } else {
                            b->state = 1; b->state_t = 0.0f;
                            b->dir = b->x < 480.0f ? 1.0f
                                                    : -1.0f;
                            g->audio_events |=
                                RB4_SFX_BOSS_GRRR;
                        }
                    }
                } else { /* investida rolante p/ outra parede */
                    b->y = b->ground_y; b->vy = 0.0f;
                    b->x += b->dir * 220.0f * dt;
                    /* v230 (Lucas: animacao andando estranha):
                     * tombo de quadrado e 90 graus por largura
                     * andada (idem quadrado comum); /89 rad
                     * girava ~1/3 mais lento que o deslocamento
                     * e ele deslizava tombando. */
                    b->angle += b->dir * 220.0f * dt /
                                b->w * 90.0f;
                    if ((b->dir < 0.0f && b->x <= b->min_x) ||
                        (b->dir > 0.0f && b->x >= b->max_x) ||
                        b->state_t > 3.6f) {
                        b->x = b->dir < 0.0f ? b->min_x
                                              : b->max_x;
                        b->shots_left++;
                        b->state = 3; b->state_t = 0.0f;
                    }
                }
            } else if (b->phase == 1) {
                /* Lacaios/perigo: chefe recua e fica invulneravel
                 * ate os lacaios cairem (ou o perigo passar). */
                int alive_minions = 0, j;
                /* v229 chefe 15 (video original do Lucas):
                 * dorme NO CHAO onde esta (quadrados: centro-
                 * direita; Minotauros: esquerda), sem recuar
                 * p/ o canto nem flutuar como PNG. */
                float alvo = world == 1 ? b->x
                                        : b->min_x + 60.0f;
                if (b->x > alvo) b->x -= 300.0f * dt;
                if (b->x < alvo) b->x += 300.0f * dt;
                if (world == 1) {
                    float alvo_a = floorf(b->angle / 360.0f +
                                          0.5f) * 360.0f;
                    b->y += (b->ground_y - b->y) * 0.2f;
                    b->angle += (alvo_a - b->angle) * 0.2f;
                    b->dir = 1.0f;
                } else
                    b->y += (((world == 4 && g->gravity_dir < 0.0f) ? b->ground_y - 240.0f : b->ground_y - 90.0f) - b->y) * 0.04f;
                for (j = 0; j < lv->enemy_count; j++)
                    if (lv->enemies[j].alive &&
                        lv->enemies[j].is_minion &&
                        !(world == 1 && b->shots_left == 1 &&
                          lv->enemies[j].behavior ==
                              RB4_BEHAVIOR_RAM))
                        alive_minions++;
                /* v229: ondas separadas por HP (quadrados
                 * hp=3, Minotauros hp=2); matar a onda acorda
                 * o chefe p/ o proximo ciclo. */
                if (world == 5 && g->spawn_invuln_t > 0.0f)
                    b->action_t = 0.0f;
                if ((alive_minions == 0 && b->state_t > 2.0f) ||
                    b->state_t > (world == 1 ? 45.0f : 16.0f)) {
                    /* v123: timeout avanca o chefe, mas lacaios
                     * vivos continuam vivos (sem ponto de graca);
                     * ouro exige derrota-los de verdade. */
                    b->phase = 2;
                    b->state = 0;
                    b->state_t = 0.0f;
                    b->action_t = 0.0f;
                    b->y = (world == 4 && g->gravity_dir < 0.0f)
                               ? b->ground_y - 330.0f : b->ground_y;
                    if (world == 3) {
                        /* Boom Boxes na fase final da 45. */
                        int k;
                        for (k = 0; k < 2 &&
                             lv->enemy_count < RB4_MAX_ENEMIES; k++) {
                            Rb4Enemy *e =
                                &lv->enemies[lv->enemy_count++];
                            memset(e, 0, sizeof(*e));
                            e->type = RB4_ENEMY_BOOM;
                            e->behavior = RB4_BEHAVIOR_BOOM;
                            e->x = e->init_x = 300.0f + k * 420.0f;
                            e->y = e->init_y = e->home_y = -60.0f;
                            e->spawn_y = -60.0f;
                            e->is_minion = 1;
                            e->behavior0 = e->behavior;
                            e->sprite0 = e->sprite;
                            e->draw_w0 = e->draw_w;
                            e->draw_h0 = e->draw_h;
                            e->min_x = 60.0f; e->max_x = 900.0f;
                            e->w = e->h = 53.25f;
                            e->speed = 100.845f; e->dir = 1.0f; /* v179 boom -10% */
                            e->init_dir = 1.0f;
                            e->hp = e->hp_max = 1;
                            e->alive = 1; e->dropped = 0;
                            e->stompable = 0; e->patrol = 1;
                            e->explode_radius = 90.0f;
                            e->fuse = 0.8f;
                            e->sprite = -1;
                            e->draw_w = e->draw_h = 72.0f;
                            e->dx = e->dy = 0.5f;
                            e->z = b->z;
                            /* v116: bomba e arma, nao ponto:
                             * counted sem somar (senao o HUD
                             * dourava com o chefe ainda vivo). */
                            e->counted = 1;
                        }
                    }
                }
            } else {
                /* v207 chefe 45 (video do Lucas, quadro a
                 * quadro + audio): ato A ele pula p/ fora pelo
                 * lado onde esta e SO entao as prensas descem
                 * em onda do lado oposto ate o lado dele
                 * (ultima coluna = refugio); volta pelo lado
                 * oposto cansado (olhos amarelos) e a pisada
                 * tira 1 coracao com boss_damage. 3 pisadas ->
                 * ato B sem chefe, prensas sozinhas nos 5
                 * padroes. Ato C ele volta, pula no canto
                 * (prensas paradas) e a bomba nasce ao lado
                 * dele rolando p/ longe, bate na parede e
                 * volta; pisar nela chuta acesa p/ o chefe.
                 * Estados: 0 calmo/entrando, 1 pulando,
                 * 2 cansado/ferido, 3 fora/esperando bomba,
                 * 4 voltando cansado, 5 saindo apos bomba. */
                if (world == 3) {
                    float lado = b->x < 480.0f ? -1.0f : 1.0f;
                    /* assenta de pe (multiplo de 360), nao
                     * de lado/de cabeca p/ baixo. */
                    float alvo_a = floorf(b->angle / 360.0f +
                                          0.5f) * 360.0f;
                    if (b->phase == 0 && b->state == 0) {
                        b->y += (b->ground_y - b->y) * 0.2f;
                        b->angle += (alvo_a - b->angle) * 0.2f;
                        b->dir = -lado;
                        if (b->shots_left &&
                            b->state_t >= 0.73f &&
                            b->state_t - dt < 0.73f)
                            g->audio_events |= RB4_SFX_BOSS_GRRR;
                        if (b->state_t >
                            (b->shots_left ? 1.0f : 2.0f)) {
                            b->dir = lado;
                            b->shots_left = lado > 0.0f ? 1 : -1;
                            b->state = 1;
                            b->state_t = 0.0f;
                            b->action_t = 0.0f;
                            /* v209 (Lucas): sai so para o
                             * lado, rolando no chao, sem pular. */
                            b->y = b->ground_y; b->vy = 0.0f;
                        }
                    } else if (b->phase == 0 && b->state == 1) {
                        /* v215 (Lucas): saida 10% mais lenta. */
                        b->x += b->dir * 378.0f * dt;
                        b->y = b->ground_y; b->vy = 0.0f;
                        /* v214 (Lucas): sem dancar pros lados;
                         * tomba mais p/ a parede e some. */
                        b->angle += b->dir * 378.0f * dt * 0.675f;
                        if (b->action_t >= 2.3f) {
                            b->x = b->dir > 0.0f ? -180.0f
                                                 : 1140.0f;
                            b->y = b->ground_y; b->vy = 0.0f;
                            /* aparece na outra parede girado. */
                            b->angle = -b->dir * 270.0f;
                            /* volta pelo lado oposto rolando
                             * no chao, sem pular. */
                            b->state = 4;
                            b->state_t = 0.0f;
                        }
                    } else if (b->phase == 0 && b->state == 4) {
                        float alvo = b->dir > 0.0f ? 220.0f
                                                   : 740.0f;
                        float passo = 260.0f * dt;
                        /* v212 (Lucas): boss_tired so com os
                         * olhos amarelos de cansado, nunca
                         * com os vermelhos. Na volta (state
                         * 4) ele ja usa os quadros cansados
                         * amarelos, como no video original;
                         * o som dispara ao reaparecer na
                         * arena (~0,35 s de volta a 260 px/s,
                         * tired a 2,46 s ja voltando visivel
                         * de olhos amarelos, pisada a 4,16 s). */
                        if (b->state_t >= 0.35f &&
                            b->state_t - dt < 0.35f)
                            g->audio_events |= RB4_SFX_BOSS_TIRED;
                        if (fabsf(alvo - b->x) <= passo) {
                            b->x = alvo;
                            b->angle = 0.0f; /* assenta de pe */
                            b->state = 2;
                            b->state_t = 0.0f;
                        } else {
                            b->x += b->dir * passo;
                            /* v214 (Lucas): volta tombando
                             * mais, 270 graus nos 400 px,
                             * num sentido so ate de pe. */
                            b->angle += b->dir * passo * 0.675f;
                        }
                        b->y = b->ground_y; b->vy = 0.0f;
                    } else if (b->phase == 0 && b->state == 2) {
                        b->y = b->ground_y;
                        b->angle += (alvo_a - b->angle) * 0.2f;
                        if (b->state_t > 3.5f) {
                            b->state = 0;
                            b->state_t = 0.0f;
                        }
                    } else if (b->phase == 2 && b->state == 0) {
                        /* v209 (Lucas): volta so pelo lado,
                         * rolando no chao; assenta de pe no
                         * canto e so entao pula reto p/ cima. */
                        float alvo = b->dir > 0.0f ? b->min_x
                                                   : b->max_x;
                        float passo = 360.0f * dt;
                        b->y = b->ground_y; b->vy = 0.0f;
                        if (fabsf(alvo - b->x) <= passo) {
                            b->x = alvo;
                            b->angle = 0.0f; /* assenta de pe */
                            b->state = 1;
                            b->state_t = 0.0f;
                            b->vy = -340.0f; /* v210 (Lucas): pulo mais baixo, sem atravessar as prensas */
                            g->audio_events |= RB4_SFX_BOSS_JUMP;
                        } else {
                            b->x += b->dir * passo;
                            /* v214: 270 graus nos 300 px. */
                            b->angle += b->dir * passo * 0.9f;
                        }
                    } else if (b->phase == 2 && b->state == 1) {
                        b->angle = alvo_a; /* reto, de pe */
                        b->vy += 560.0f /* v208 gravidade do pulo do video */ * dt;
                        b->y += b->vy * dt;
                        if (b->state_t > 0.5f &&
                            b->y >= b->ground_y) {
                            b->y = b->ground_y; b->vy = 0.0f;
                            b->state = 3;
                            b->state_t = 0.0f;
                            b->action_t = 0.0f;
                        }
                    } else if (b->phase == 2 && b->state == 3) {
                        int j, vivo = 0;
                        float canto = lado > 0.0f ? b->max_x
                                                  : b->min_x;
                        b->x = canto;
                        b->y = b->ground_y;
                        b->angle = alvo_a;
                        b->dir = -lado;
                        for (j = 0; j < lv->enemy_count; j++)
                            if (lv->enemies[j].alive &&
                                lv->enemies[j].type ==
                                    RB4_ENEMY_BOMB)
                                vivo = 1;
                        if (!vivo && b->action_t > 2.0f) {
                            /* bomba explodiu longe: pula de
                             * novo e chama outra. */
                            b->state = 1;
                            b->state_t = 0.0f;
                            b->vy = -340.0f; /* v210 (Lucas): pulo mais baixo, sem atravessar as prensas */
                            g->audio_events |= RB4_SFX_BOSS_JUMP;
                        } else if (!vivo && b->action_t > 0.05f &&
                                   lv->enemy_count > 0) {
                            /* v208 (Lucas): Boombox vem da
                             * direcao contraria do chefe. */
                            Rb4Enemy *e = &lv->enemies[0];
                            e->alive = 1; e->dropped = 1;
                            e->x = lado > 0.0f ? -50.0f : 1010.0f;
                            e->y = b->ground_y + 43.0f;
                            e->init_x = e->x;
                            e->init_y = e->home_y = e->y;
                            e->speed = e->speed0 = 100.0f;
                            e->dir = lado > 0.0f ? 1.0f : -1.0f;
                            e->fuse_t = 0.0f;
                            e->fuse = 4.0f; /* v216 */
                            e->state = 0; e->t = 0.0f;
                            e->roll_deg = 0.0f;
                            e->vy = 0.0f; e->hp = 1;
                            e->counted = 1;
                            e->phase_raw = 2.0f;
                            b->minions_spawned = 1;
                        }
                    } else if (b->phase == 2 && b->state == 2) {
                        b->y = b->ground_y;
                        b->angle += (alvo_a - b->angle) * 0.2f;
                        if (b->state_t > 0.8f && b->hp > 0) {
                            g->audio_events |= RB4_SFX_BOSS_GRRR;
                            b->dir = lado;
                            b->state = 5;
                            b->state_t = 0.0f;
                            b->y = b->ground_y; b->vy = 0.0f;
                        }
                    } else if (b->phase == 2 && b->state == 5) {
                        /* v215 (Lucas): saida 10% mais lenta. */
                        b->x += b->dir * 378.0f * dt;
                        b->y = b->ground_y; b->vy = 0.0f;
                        /* v214: tomba mais p/ a parede e some. */
                        b->angle += b->dir * 378.0f * dt * 0.675f;
                        if (b->state_t >= 1.2f) {
                            /* volta pelo lado oposto, so
                             * rolando pelo chao. */
                            b->x = b->dir > 0.0f ? -150.0f
                                                 : 1110.0f;
                            b->y = b->ground_y; b->vy = 0.0f;
                            b->angle = -b->dir * 270.0f;
                            b->shots_left = 0;
                            b->state = 0;
                            b->state_t = 0.0f;
                            b->action_t = 0.0f;
                        }
                    }
                }
                int canto45 = world == 3;
                /* Ataque -> investida -> cansado (janela).
                 * v228 chefe 15 (video original): parado de
                 * pe ~2 s olhando a bolinha, investe pulando
                 * em arco pela arena ate a parede, cansa de
                 * olhos amarelos ~3 s (janela da pisada).
                 * Antes ele rolava devagar atras da bolinha
                 * 2,7 s, quicava 1,15 s e cansava 1,7 s. */
                if (!canto45 && b->state == 0 &&
                    b->state_t > (world == 1 ? 1.0f : 2.7f)) {
                    b->state = 1;
                    b->state_t = 0.0f;
                    b->dir = g->px < b->x ? -1.0f : 1.0f;
                    if (world == 1 && b->x <= b->min_x + 1.0f)
                        b->dir = 1.0f;
                    if (world == 1 && b->x >= b->max_x - 1.0f)
                        b->dir = -1.0f;
                    if (world == 1) {
                        /* v229 (video original): investida
                         * ROLANTE rente ao chao, sem pular;
                         * boss_grrr ao correr atras. */
                        b->vy = 0.0f; b->y = b->ground_y;
                        g->audio_events |= RB4_SFX_BOSS_GRRR;
                    } else if (world == 2) {
                        b->vy = -520.0f; /* quica perseguindo */
                        g->audio_events |= RB4_SFX_BOSS_JUMP;
                    } else if (world == 4 || world == 5)
                        g->audio_events |= RB4_SFX_BOSS_JUMP; /* v108 */
                } else if (!canto45 && b->state == 1 &&
                           b->state_t > (world == 1 ? 3.6f
                                                    : 1.15f)) {
                    /* v98: chefe 45 nao cansa (dano so por bomba);
                     * chefe 75 rola continuo, sem janela parada
                     * longa: cansado curto dele e 1,7 s como os
                     * outros, mas sem fase de lacaios. */
                    b->state = world == 3 ? 0 : 2;
                    if (b->state == 2)
                        g->audio_events |= RB4_SFX_BOSS_TIRED;
                    b->state_t = 0.0f;
                } else if (!canto45 && b->state == 2 &&
                           b->state_t > (world == 1 ? 3.0f
                                                    : 1.7f)) {
                    b->state = 0;
                    b->state_t = 0.0f;
                }
                if (world == 1) {
                    /* parado olhando; investida atravessa a
                     * arena (660 px em ~1,6 s); cansado. */
                    /* 22,6% da largura/s no video: ~220. */
                    spd = b->state == 1 ? 220.0f : 0.0f;
                } else {
                    if (b->state == 1) spd *= 2.6f;
                    if (b->state == 2) spd = 0.0f;
                }
                /* v226: machucado nao vira atras da bolinha
                 * a cada quadro (ficava preso oscilando sob
                 * ela, de lado, no video v225): foge na
                 * direcao do acerto ate o hurt passar. */
                if (b->state == 0 && b->hurt_t <= 0.0f &&
                    fabsf(g->px - b->x) > 40.0f)
                    b->dir = g->px < b->x ? -1.0f : 1.0f;
                /* v107: jogador fora da faixa do chefe (spawn):
                 * mira no centro, nao encurrala no canto. */
                if (b->state == 0 &&
                    (g->px < b->min_x || g->px > b->max_x))
                    b->dir = b->x < (b->min_x + b->max_x) * 0.5f
                                 ? 1.0f : -1.0f;
                /* v104: encostado no limite, vira p/ o centro
                 * (60/75 cansavam em loop no canto). */
                if (b->state == 0 && b->x <= b->min_x + 1.0f &&
                    g->px < b->x) b->dir = 1.0f;
                if (b->state == 0 && b->x >= b->max_x - 1.0f &&
                    g->px > b->x) b->dir = -1.0f;
                if (!canto45) {
                    b->x += b->dir * spd * dt;
                    if (b->state != 2)
                        /* v230: chefe 1 tomba 90 graus por
                         * largura (video: diagonal a cada
                         * ~0,35 s a 220 px/s); os outros
                         * mantem o giro antigo. */
                        b->angle += b->dir * spd * dt *
                                    (world == 1 ? 90.0f / b->w
                                                : 57.2958f / 89.0f);
                }
                if (world == 1 && b->state == 0) {
                    /* v228: parado assenta de pe olhando.
                     * v230: suavizacao por dt (0,2/quadro
                     * dependia do fps e girava de volta
                     * rapido demais apos a pisada). */
                    float alvo_a = floorf(b->angle / 360.0f + 0.5f) * 360.0f;
                    float k = dt * 7.0f;
                    if (k > 1.0f) k = 1.0f;
                    b->angle += (alvo_a - b->angle) * k;
                }
                if (world != 3 && b->state == 2) {
                    /* v226 (Lucas video v225): cansado
                     * assenta DE PE (multiplo de 360), nao
                     * de lado (90): a cara de tonto deitada
                     * parecia chefe travado sem expressao. */
                    float alvo_a = floorf(b->angle / 360.0f + 0.5f) * 360.0f;
                    b->angle += (alvo_a - b->angle) * 0.2f;
                }
                if (world != 3 && b->x < b->min_x &&
                    !(world == 1 && b->state == 0)) {
                    /* v228: chefe 15 espera no canto (x=75)
                     * apos os lacaios e investe dali. */
                    b->x = b->min_x;
                    if (b->state == 1) {
                        b->state = 2;
                        if (b->state == 2)
                            g->audio_events |= RB4_SFX_BOSS_TIRED;
                        b->state_t = 0.0f;
                    }
                    b->dir = 1.0f;
                }
                if (world != 3 && b->x > b->max_x) {
                    b->x = b->max_x;
                    if (b->state == 1) {
                        b->state = 2;
                        if (b->state == 2)
                            g->audio_events |= RB4_SFX_BOSS_TIRED;
                        b->state_t = 0.0f;
                    }
                    b->dir = -1.0f;
                }
                /* Vertical: quique (15/30), gravidade invertida
                 * (60: chefe alterna chao/teto), repouso.
                 * Chefe 45 cuida do proprio y acima. */
                if (world == 3) {
                } else if (world == 4) {
                    /* v98: chefe 60 segue a gravidade do jogador,
                     * nao relogio (cansava no teto inalcançavel). */
                    float alvo_y = g->gravity_dir < 0.0f
                                       ? b->ground_y - 330.0f
                                       : b->ground_y;
                    b->y += (alvo_y - b->y) * (dt * 6.0f > 1.0f ? 1.0f : dt * 6.0f); /* v103: queda rapida chao/teto */
                } else if (b->vy != 0.0f || b->y < b->ground_y) {
                    b->vy += lv->gravity * 0.85f * dt;
                    b->y += b->vy * dt;
                    if (b->y >= b->ground_y) {
                        b->y = b->ground_y;
                        b->vy = (b->state == 1 && world <= 2)
                                    ? -430.0f : 0.0f;
                    }
                } else {
                    b->y += (b->ground_y - b->y) * 0.2f;
                }
            }
            /* Contato (v124: fase 3 do chefe 75 ele some do
             * desenho; contato invisivel zerava as chaves). */
            if (b->phase != 3 &&
                circle_rect_overlap(g->px, g->py, r * 0.92f,
                                    b->x - b->w * 0.5f,
                                    b->y - b->h * 0.5f, b->w, b->h)) {
                /* Contato por cima: pisada. v222 (Lucas,
                 * vendo o video v221): a bolinha ficava
                 * pulando em cima do boss acordado sem
                 * levar dano -- no original contato com o
                 * boss machuca, por cima tambem; so a
                 * pisada no cansado (olhos amarelos,
                 * state 2) tira coracao dele. Fora da
                 * janela, cair na cabeca dele tira
                 * coracao da bolinha, igual ao contato
                 * lateral. */
                int stomp = g->vy * g->gravity_dir > -60.0f &&
                            (g->py - b->y) * g->gravity_dir <
                                -b->h * 0.22f;
                /* v81: chefe cansado deitado tambem apanha
                 * rolando de lado com embalo (original), sem
                 * precisar pular. */
                int roll_hit = !stomp && b->state == 2 &&
                    fabsf(g->vx) > 260.0f &&
                    ((g->px < b->x && g->vx > 0.0f) ||
                     (g->px > b->x && g->vx < 0.0f));
                if ((stomp || roll_hit) && b->state == 2 &&
                    b->phase != 1 && b->hurt_t <= 0.0f &&
                    (world != 3 || b->phase == 0)) {
                    b->hp--;
                    b->hurt_t = 0.7f;
                    if (roll_hit && !stomp) {
                        g->vx = -g->vx * 0.55f;
                        g->vy = -320.0f * g->gravity_dir;
                    } else {
                        g->vy = -lv->jump_velocity * 0.95f *
                                g->gravity_dir;
                    }
                    g->grounded = 0;
                    /* v222: janela curta p/ sair do
                     * contato apos a pisada (idem pisada
                     * em inimigo); sem ela o frame
                     * seguinte, ainda sobreposto e com
                     * ele ja acordado, virava dano. */
                    /* v225: 0,95 s -- com 0,6 a bolinha
                     * recai na cabeca do acordado aos
                     * 0,78 s sem direcionar e tomava dano
                     * logo apos a pisada certa (15/30). */
                    if (g->invuln_t < 0.95f) g->invuln_t = 0.95f;
                    g->audio_events |= RB4_SFX_BOSS_HIT;
                    if (b->hp == 3 && b->phase == 0 && world != 5) {
                        int j;
                        b->phase = 1;
                        /* v229 chefe 15 (video original):
                         * olhos vermelhos, grrr, endireita ~1 s
                         * e pula alto no lugar; lacaios so
                         * caem depois da aterrissagem. */
                        b->state = world == 1 ? 3 : 0;
                        b->state_t = 0.0f;
                        b->action_t = 0.0f;
                        b->minions_spawned = world == 1 ? 0 : 1;
                        if (world == 1) {
                            /* v230: grrr NAO toca junto do
                             * boss_damage da pisada (video:
                             * dano 17,21, grrr 17,96, pulo
                             * 18,96). Ele dispara na pausa
                             * (state 3) aos 0,75 s; aqui so
                             * arma a onda. */
                            b->shots_left = 1;
                        }
                        for (j = 0; j < lv->enemy_count; j++) {
                            Rb4Enemy *e = &lv->enemies[j];
                            if (world == 1 && e->is_minion)
                                e->alive = 0; /* caem na onda */
                            else if (e->is_minion && !e->dropped &&
                                !(world == 3 &&
                                  e->type == RB4_ENEMY_BOMB)) {
                                e->alive = 1;
                                e->y = e->spawn_y;
                                e->vy = 0.0f;
                            }
                        }
                    } else if (b->hp <= 0) {
                        if (world == 5 && g->boss_keys_have < 3) {
                            int j;
                            b->phase = 3;
                            b->state = 2;
                            g->audio_events |= RB4_SFX_BOSS5_CRASH;
                            b->action_t = 0.0f;
                            g->boss_keys_active = 1;
                            g->boss_keys_have = 0;
                            g->boss_key_x[0] = 180.0f;
                            g->boss_key_x[1] = 780.0f;
                            g->boss_key_x[2] = 300.0f;
                            for (j = 0; j < 3; j++) {
                                g->boss_key_y[j] = b->ground_y - 110.0f;
                                g->boss_key_taken[j] = 0;
                            }
                        } else {
                            int cena;
                            b->defeated = 1;
                            cena = cena_boss_da_fase(lv->id);
                            if (cena >= 0) {
                                finish_level(g);
                                cena_iniciar(g, cena, 0, 2);
                            }
                            else finish_level(g);
                        }
                    } else {
                        /* v226: levou a pisada, foge rolando
                         * p/ longe da bolinha e ja entra na
                         * investida brava em seguida (expressao
                         * muda: cansado -> machucado/bravo ->
                         * investida -> cansado), em vez de ficar
                         * parado de lado sob ela. */
                        b->state = 0;
                        /* v228 chefe 15: levou a pisada, fica
                         * bravo de pe olhando a bolinha ~1,2 s
                         * e investe de novo (original), sem
                         * fugir rolando. */
                        /* v230 (Lucas: sons fora de sincronia;
                         * video original): pisada->grrr+investida
                         * em 0,75 s (7,18->7,93; 12,39->13,14),
                         * nao 0,9 s. state_t comeca em 0,25 p/
                         * o limiar de 1,0 s cair nos 0,75 s. */
                        b->state_t = world == 3 ? 0.0f
                                     : world == 1 ? 0.25f : 1.9f;
                        if (world == 1)
                            b->dir = g->px < b->x ? -1.0f : 1.0f;
                        else if (world != 3)
                            b->dir = g->px < b->x ? 1.0f : -1.0f;
                    }
                } else if (b->state == 2 ||
                           (b->phase == 1 &&
                            (world == 3 || world == 4))) {
                    /* Cansado (janela de pisada, incl. o
                     * hurt_t logo apos o acerto) ou chefe
                     * fora de cena na fase 1 (45/60):
                     * quica/empurra sem dano e sem
                     * atravessar o chefe. v222: pisada
                     * fora da janela NAO entra aqui --
                     * cai no dano abaixo. */
                    if ((g->py - b->y) * g->gravity_dir <
                        -b->h * 0.22f) {
                        g->vy = -620.0f * g->gravity_dir;
                        g->grounded = 0;
                        /* v107: sem isto o frame seguinte (subindo)
                         * virava dano lateral. */
                        if (g->invuln_t < 0.5f) g->invuln_t = 0.5f;
                    } else if (!(b->phase == 1 &&
                                 (world == 3 || world == 4))) {
                        /* v140: chefe 45/60 saindo de cena na
                         * fase 1 nao empurra o jogador pela
                         * arena (arrastava p/ o sensor de
                         * gravidade e tirava coracao); por
                         * cima continua quicando. Nos mundos
                         * de lacaios ele fica visivel e solido. */
                        float lado = g->px < b->x ? -1.0f : 1.0f;
                        g->px = b->x + lado * (b->w * 0.5f + r * 0.92f);
                    }
                } else if (g->invuln_t > 0.0f &&
                           (g->py - b->y) * g->gravity_dir <
                               -b->h * 0.22f) {
                    /* v119: por cima invulneravel quica, sem
                     * teleporte lateral (idem inimigo). */
                    g->vy = -620.0f * g->gravity_dir;
                    g->grounded = 0;
                } else {
                    /* v118: invulneravel nao atravessa o chefe
                     * (acampava atras dele); empurra p/ lateral. */
                    float lado = g->px < b->x ? -1.0f : 1.0f;
                    if (g->invuln_t > 0.0f)
                        g->px = b->x + lado * (b->w * 0.5f + r * 0.92f);
                    damage_player(g, lado);
                }
            }
        }
    }
}

/* Caixas multiplas reusando a fisica da caixa unica via espelho. */
static void crate_load_mirror(Rb4Game *g, Rb4Crate *c)
{
    g->level.crate_init_x = c->init_x;
    g->level.crate_init_y = c->init_y;
    g->level.crate_w = c->w;
    g->level.crate_h = c->h;
    g->crate_x = c->x;
    g->crate_y = c->y;
    g->crate_vx = c->vx;
    g->crate_vy = c->vy;
    g->crate_angle = c->angle;
    g->crate_tip_dir = c->tip_dir;
    g->crate_tip_base = c->tip_base;
    g->crate_tip_charge = c->tip_charge;
    g->crate_tip_cooldown = c->tip_cooldown;
    g->crate_tip_contact = c->tip_contact;
    g->crate_water_sad_done = c->water_sad_done;
    g->crate_ang_vel = c->ang_vel;
    g->crate_grounded = c->grounded;
    g->crate_density = c->density;
}
static void crate_store_mirror(Rb4Game *g, Rb4Crate *c)
{
    c->x = g->crate_x;
    c->y = g->crate_y;
    c->vx = g->crate_vx;
    c->vy = g->crate_vy;
    c->angle = g->crate_angle;
    c->tip_dir = g->crate_tip_dir;
    c->tip_base = g->crate_tip_base;
    c->tip_charge = g->crate_tip_charge;
    c->tip_cooldown = g->crate_tip_cooldown;
    c->tip_contact = g->crate_tip_contact;
    c->water_sad_done = g->crate_water_sad_done;
    c->ang_vel = g->crate_ang_vel;
    c->grounded = g->crate_grounded;
}

/* v242 (Lucas 2026-12-27): carrinho (cargo) da fase 6
 * ainda sem colisao com a caixa -- empurrada no plato, a
 * caixa entrava pelo piso/parede do U e empurrava o cargo
 * de dentro, sobreposta a estrutura; dirigindo o cargo
 * contra a caixa, ele ultrapassava ela. Escopo so fase 6:
 * fora do U o cargo e solido pela bbox inteira (caixa para
 * na parede externa e empurra o cargo p/ rolar; cargo
 * andando empurra a caixa a frente, sem ultrapassar;
 * caixa encostada em parede de terreno barra o cargo).
 * Dentro do U so caindo por cima: assenta no piso do
 * cargo e acompanha ele.
 * v243 (Lucas 2026-12-27 20:25): nao era a caixa de fora
 * -- e a caixa que ele coloca EM CIMA do carrinho p/
 * passar de fase, sem colisao: apoiada no topo da parede
 * alta ela caia atraves do cargo ate o plato (a bbox
 * ejetava p/ o lado) e cruzando a borda p/ dentro do U
 * tambem era ejetada. Agora as tres superficies de cima
 * apoiam a caixa (topo da parede esquerda, piso do U e
 * topo da parede direita): assenta, e carregada com o
 * cargo andando e desliza de uma superficie p/ outra
 * empurrada por cima, caindo p/ dentro do U sem ejeccao.
 * Por fora, no plato, continua a regra v242. Chamado em
 * update_crates e no
 * fim do passo (o empurrao do jogador e o movimento do
 * cargo acontecem depois de update_crates; sem a 2a
 * chamada a sobreposicao era desenhada). */
static void collide_crates_cargo6(Rb4Game *g, float dt)
{
    Rb4Level *lv = &g->level;
    Rb4Body *b = NULL;
    float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
    float floor_top, inner_l, inner_r;
    int i, pi;
    if (lv->id != 6) return;
    for (i = 0; i < lv->body_count; i++)
        if (strcmp(lv->bodies[i].name, "cargo") == 0)
            b = &lv->bodies[i];
    if (!b) return;
    for (pi = 0; pi < body_poly_total(g, b); pi++) {
        int nv, vi;
        const float (*v)[2] = body_poly_verts(g, b, pi, &nv);
        for (vi = 0; vi < nv; vi++) {
            float wx, wy;
            poly_world_vert(b, v, vi, &wx, &wy);
            if (wx < minx) minx = wx;
            if (wx > maxx) maxx = wx;
            if (wy < miny) miny = wy;
            if (wy > maxy) maxy = wy;
        }
    }
    if (maxx < -1e8f) return;
    floor_top = miny + 58.0f; /* piso do U (y-69,4 no repouso) */
    inner_l = b->x - 71.7f;
    inner_r = b->x + 71.7f;
    /* v245 (Lucas video original fase 6): no original o
     * jogador desce DENTRO do carrinho vazio segurando p/
     * direita e fica dentro; aqui ele era ejetado na
     * ladeira, caia na frente e morria no inimigo de
     * baixo. Dentro do U (centro entre as paredes, abaixo
     * do topo da parede alta e sem estar pulando p/ fora),
     * as paredes seguram e o jogador acompanha o cargo,
     * igual a caixa apoiada. Pulando (vy forte p/ cima)
     * sai normal; em cima da caixa dentro do cargo o
     * centro ja esta acima do topo da parede e nada muda.
     * Empurrando de volta o cargo inclina e o centro sobe
     * um pouco acima do topo da parede baixa: ele escapava
     * por cima dela p/ fora. A faixa vai 34 px acima do
     * topo (ainda abaixo do centro em cima da caixa). */
    if (g->px > inner_l && g->px < inner_r &&
        g->py > miny - 34.0f && g->py < floor_top + 10.0f &&
        g->vy > -200.0f) {
        float r = lv->player_radius;
        g->px += b->vx * dt * 0.5f; /* 2 chamadas por passo */
        if (g->px < inner_l + r) g->px = inner_l + r;
        if (g->px > inner_r - r) g->px = inner_r - r;
    }
    /* v245 (video original fase 6): empurrando o carrinho
     * de volta p/ a estrutura (de dentro ou de fora), ele
     * travava em x4787: a roda esquerda encostava no
     * degrau do terreno (x4689) e a correcao posicional
     * das juntas cancelava o servo de 95 px/s todo quadro
     * (vx -50, posicao congelada). No original ele volta
     * rolando ate a estrutura. Empurrao em contato anda
     * posicional a 95 px/s (como o andaime roteirizado),
     * sem passar da parede final; descendo livre com
     * |vx| maior que o empurrao nada muda. */
    if (fabsf(g->input_axis) > 0.3f &&
        fabsf(g->py - b->y) < 150.0f) {
        float dir = g->input_axis > 0.0f ? 1.0f : -1.0f;
        /* contato real: parede interna do lado do empurrao
         * ou face externa oposta. Dentro empurrando p/ a
         * esquerda o centro fica em minx+~54 (parede+raio),
         * nao a direita do centro do cargo. */
        int contato = (dir > 0.0f &&
                       ((g->px > maxx - 80.0f && g->px < maxx - 5.0f) ||
                        (g->px > minx - 60.0f && g->px < minx + 15.0f))) ||
                      (dir < 0.0f &&
                       ((g->px > minx + 5.0f && g->px < minx + 80.0f) ||
                        (g->px > maxx - 15.0f && g->px < maxx + 60.0f)));
        if (contato && b->vx * dir < 95.0f &&
            !(dir > 0.0f && maxx >= 5220.0f)) {
            float dx = dir * 120.0f * dt * 0.5f; /* 2 chamadas */
            /* acompanha a inclinacao sob as rodas: sem o dy
             * a roda penetrava a ladeira/degrau e a correcao
             * do terreno+juntas devolvia o conjunto. */
            float dy = dx * tanf(b->angle * (float)M_PI / 180.0f);
            int wi;
            b->x += dx; b->y += dy;
            b->vx = dir * 120.0f;
            b->state = 1;
            for (wi = 0; wi < lv->body_count; wi++)
                if (strncmp(lv->bodies[wi].name, "wheel", 5) == 0) {
                    lv->bodies[wi].x += dx;
                    lv->bodies[wi].y += dy;
                    lv->bodies[wi].vx = dir * 120.0f;
                }
            minx += dx; maxx += dx;
            inner_l += dx; inner_r += dx;
        }
    }
    /* v245 (video original fase 6): descendo, o carrinho
     * atropela o quadrado de baixo (ele some sob a roda e
     * a medalha conta). Aqui ele sobrevivia, atravessava
     * o cargo e depois barrava a volta do carrinho p/ a
     * estrutura. Cargo andando sobre o inimigo na parte
     * de baixo derrota ele, igual a pisada. Parado, o
     * inimigo continua bloqueado pelo corpo (v226). */
    if (fabsf(b->vx) > 40.0f) {
        int ei;
        for (ei = 0; ei < lv->enemy_count; ei++) {
            Rb4Enemy *e = &lv->enemies[ei];
            if (!e->alive) continue;
            if (e->x > minx - 10.0f && e->x < maxx + 10.0f &&
                e->y > floor_top - 20.0f)
                enemy_defeated_ex(g, e, 1);
        }
    }
    for (i = 0; i < lv->crate_count; i++) {
        Rb4Crate *c = &lv->crates[i];
        float cx = c->x + c->w * 0.5f;
        float bottom = c->y + c->h;
        float ox, oy, dir, target_x;
        int blocked = 0, k;
        /* v243: superficies de cima do cargo apoiam a
         * caixa colocada em cima dele -- topo da parede
         * direita (miny), topo da esquerda (miny+40,5) e
         * piso do U (floor_top). So vindo de cima (fundo
         * perto do topo da superficie, sem subir rapido):
         * caixa no plato empurrada contra a parede tem o
         * fundo bem abaixo dos topos e segue p/ a regra
         * de fora da v242. Apoiado, acompanha o cargo
         * (metade do deslocamento em cada chamada, sao 2
         * por passo) e pode ser empurrado de uma
         * superficie p/ outra por cima. */
        {
            float sup_top[3], sup_l[3], sup_r[3];
            int s, supported = -1;
            sup_top[0] = miny;            /* parede direita */
            sup_l[0] = inner_r; sup_r[0] = maxx;
            sup_top[1] = miny + 40.5f;    /* parede esquerda */
            sup_l[1] = minx;    sup_r[1] = inner_l;
            sup_top[2] = floor_top;       /* piso do U */
            sup_l[2] = inner_l; sup_r[2] = inner_r;
            for (s = 0; s < 3; s++) {
                float ov = (c->x + c->w < sup_r[s] ? c->x + c->w
                                                   : sup_r[s]) -
                           (c->x > sup_l[s] ? c->x : sup_l[s]);
                if (ov < 20.0f) continue;
                if (bottom < sup_top[s] - 26.0f) continue;
                if (bottom > sup_top[s] + 34.0f) continue;
                if (c->vy < -50.0f) continue;
                supported = s;
                break;
            }
            if (supported >= 0) {
                c->y = sup_top[supported] - c->h;
                if (c->vy > 0.0f) c->vy = 0.0f;
                c->grounded = 1;
                c->x += b->vx * dt * 0.5f;
                if (supported == 2) {
                    /* dentro do U: paredes seguram a caixa */
                    if (c->x < inner_l) c->x = inner_l;
                    if (c->x + c->w > inner_r)
                        c->x = inner_r - c->w;
                }
                /* Atrito: quem carrega e o deslocamento
                 * acima; vx da caixa e so o relativo ao
                 * cargo (empurrao do jogador por cima).
                 * vx = vx do cargo somava duas vezes no
                 * update_crate e a caixa escorregava p/
                 * fora do topo com o cargo andando. */
                c->vx *= 0.5f;
                continue;
            }
            /* Caindo por cima p/ dentro do U (cruzando a
             * borda da parede): deixa cair ate o piso, sem
             * a ejeccao lateral da bbox. */
            if (cx > inner_l && cx < inner_r &&
                bottom <= floor_top + 34.0f &&
                c->y < floor_top && c->vy >= -50.0f)
                continue;
        }
        ox = (c->x + c->w < maxx ? c->x + c->w : maxx) -
             (c->x > minx ? c->x : minx);
        oy = (bottom < maxy ? bottom : maxy) -
             (c->y > miny ? c->y : miny);
        if (ox <= 0.0f || oy <= 0.0f) continue;
        dir = cx < b->x ? -1.0f : 1.0f;
        target_x = dir < 0.0f ? minx - c->w : maxx;
        /* Caixa sem para onde ir (parede de terreno logo
         * atras dela): quem para e o cargo. */
        for (k = 0; k < lv->segment_count; k++) {
            const Rb4Segment *sg = &lv->segments[k];
            float sdx = fabsf(sg->x2 - sg->x1);
            float sdy = fabsf(sg->y2 - sg->y1);
            if (sdy < sdx * 0.8f) continue;
            if (segment_intersects_rect(sg, target_x + 4.0f,
                    c->y + 10.0f, c->w - 8.0f, c->h - 20.0f))
                blocked = 1;
        }
        if (blocked) {
            float dx = dir < 0.0f ? (c->x + c->w) - minx
                                  : c->x - maxx;
            int wi;
            b->x += dx;
            for (wi = 0; wi < lv->body_count; wi++)
                if (strncmp(lv->bodies[wi].name, "wheel", 5) == 0)
                    lv->bodies[wi].x += dx;
            if ((dir < 0.0f && b->vx < 0.0f) ||
                (dir > 0.0f && b->vx > 0.0f))
                b->vx = 0.0f;
            continue;
        }
        b->state = 1; /* contato acorda o cargo (sleep v105) */
        /* Empurrao da caixa (jogador atras dela) rola o
         * cargo p/ frente; cargo andando empurra a caixa. */
        if ((dir < 0.0f && c->vx > 0.0f) ||
            (dir > 0.0f && c->vx < 0.0f) ||
            (fabsf(g->input_axis) > 0.3f &&
             ((dir < 0.0f && g->input_axis > 0.0f &&
               g->px < cx) ||
              (dir > 0.0f && g->input_axis < 0.0f &&
               g->px > cx)))) {
            float alvo = -dir * 95.0f;
            if ((alvo > 0.0f && b->vx < alvo) ||
                (alvo < 0.0f && b->vx > alvo))
                b->vx = alvo;
        }
        c->x = target_x;
        if ((dir < 0.0f && b->vx < 0.0f) ||
            (dir > 0.0f && b->vx > 0.0f))
            c->vx = b->vx;
        else if ((dir < 0.0f && c->vx > 0.0f) ||
                 (dir > 0.0f && c->vx < 0.0f))
            c->vx = 0.0f;
    }
}
static void update_crates(Rb4Game *g, float dt)
{
    int i, j;
    for (i = 0; i < g->level.crate_count; i++) {
        crate_load_mirror(g, &g->level.crates[i]);
        update_crate(g, dt);
        crate_store_mirror(g, &g->level.crates[i]);
    }
    /* v126: caixas colidem entre si (fases 6/9/11): antes
     * atravessavam/sobrepunham e empilhar era impossivel. */
    for (i = 0; i < g->level.crate_count; i++)
        for (j = i + 1; j < g->level.crate_count; j++) {
            Rb4Crate *a = &g->level.crates[i];
            Rb4Crate *b = &g->level.crates[j];
            float ox = (a->x + a->w < b->x + b->w ? a->x + a->w
                                                  : b->x + b->w) -
                       (a->x > b->x ? a->x : b->x);
            float oy = (a->y + a->h < b->y + b->h ? a->y + a->h
                                                  : b->y + b->h) -
                       (a->y > b->y ? a->y : b->y);
            if (ox <= 0.0f || oy <= 0.0f) continue;
            if (oy < ox) { /* apoio vertical: a de cima assenta */
                Rb4Crate *top = a->y < b->y ? a : b;
                Rb4Crate *bot = top == a ? b : a;
                top->y = bot->y - top->h;
                if (top->vy > 0.0f) top->vy = 0.0f;
                top->grounded = 1;
                /* v127: atrito carrega a de cima junto */
                top->x += bot->vx * dt * 0.8f;
                top->vx += (bot->vx - top->vx) * 0.5f;
            } else { /* empurrao horizontal, metade cada */
                float dir = (a->x + a->w * 0.5f <
                             b->x + b->w * 0.5f) ? -1.0f : 1.0f;
                float ax0 = a->x, bx0 = b->x;
                int k;
                a->x += dir * ox * 0.5f;
                b->x -= dir * ox * 0.5f;
                a->vx *= 0.5f; b->vx *= 0.5f;
                /* v127: nao embute em parede ingreme.
                 * v139: quem reverteu por parede nao anda;
                 * a outra caixa anda o ox inteiro (antes so
                 * metade e o par seguia sobreposto). */
                {
                    int a_wall = 0, b_wall = 0;
                    for (k = 0; k < g->level.segment_count; k++) {
                        const Rb4Segment *s = &g->level.segments[k];
                        float sdx = fabsf(s->x2 - s->x1);
                        float sdy = fabsf(s->y2 - s->y1);
                        if (sdy < sdx * 0.8f) continue;
                        if (segment_intersects_rect(s, a->x + 4.0f,
                                a->y + 10.0f, a->w - 8.0f, a->h - 20.0f))
                            a_wall = 1;
                        if (segment_intersects_rect(s, b->x + 4.0f,
                                b->y + 10.0f, b->w - 8.0f, b->h - 20.0f))
                            b_wall = 1;
                    }
                    if (a_wall && !b_wall) {
                        a->x = ax0; b->x = bx0 - dir * ox;
                    } else if (b_wall && !a_wall) {
                        b->x = bx0; a->x = ax0 + dir * ox;
                    } else if (a_wall && b_wall) {
                        a->x = ax0; b->x = bx0;
                    }
                    /* v139: a posicao cheia tambem nao pode
                     * embutir na parede do outro lado. */
                    if (a_wall != b_wall) {
                        for (k = 0; k < g->level.segment_count; k++) {
                            const Rb4Segment *s = &g->level.segments[k];
                            float sdx = fabsf(s->x2 - s->x1);
                            float sdy = fabsf(s->y2 - s->y1);
                            if (sdy < sdx * 0.8f) continue;
                            if (!a_wall && segment_intersects_rect(s,
                                    a->x + 4.0f, a->y + 10.0f,
                                    a->w - 8.0f, a->h - 20.0f))
                                a->x = ax0 + dir * ox * 0.5f;
                            if (!b_wall && segment_intersects_rect(s,
                                    b->x + 4.0f, b->y + 10.0f,
                                    b->w - 8.0f, b->h - 20.0f))
                                b->x = bx0 - dir * ox * 0.5f;
                        }
                    }
                }
            }
        }
    /* v226 (Lucas fotos 2026-12-25): caixa sem colisao com
     * o carrinho -- empurrada, atravessava a estrutura.
     * Resolve contra a bbox de cada poligono do corpo:
     * por cima assenta (e acompanha corpo movel), de lado
     * para na parede do corpo. */
    for (i = 0; i < g->level.crate_count; i++) {
        Rb4Crate *c = &g->level.crates[i];
        int bi, pi, vi;
        for (bi = 0; bi < g->level.body_count; bi++) {
            Rb4Body *b = &g->level.bodies[bi];
            int np;
            if (b->sensor || b->radius > 0.0f ||
                b->kind == RB4_BODY_DOOR ||
                b->kind == RB4_BODY_BUTTON ||
                b->kind == RB4_BODY_CRATE || b->no_draw)
                continue;
            if (strncmp(b->name, "hamPatch", 8) == 0 ||
                strncmp(b->name, "link", 4) == 0)
                continue;
            /* v226: so carrinho/cargo (pedido do Lucas);
             * caixa apoiada em prancha/viga segue como
             * antes (regressao v176 fase 4). */
            if (strcmp(b->name, "plane1") != 0 &&
                strncmp(b->name, "cargo", 5) != 0 &&
                strncmp(b->name, "cart", 4) != 0)
                continue;
            /* v242: cargo da fase 6 tem colisao propria
             * (collide_crates_cargo6, abaixo). */
            if (g->level.id == 6 &&
                strcmp(b->name, "cargo") == 0)
                continue;
            /* v226 perf: idem, rejeita corpo longe da caixa */
            if (fabsf(b->x - (c->x + c->w * 0.5f)) >
                    b->w + 320.0f ||
                fabsf(b->y - (c->y + c->h * 0.5f)) >
                    b->h + 320.0f)
                continue;
            /* v226: carrinho plane1 = paredes + piso do U
             * (poligono real e so a prancha do topo). */
            {
                int scaffold = strcmp(b->name, "plane1") == 0 &&
                               b->w > 120.0f && b->h > 120.0f;
                np = scaffold ? 3 : body_poly_total(g, b);
            for (pi = 0; pi < np; pi++) {
                float minx = 1e9f, maxx = -1e9f;
                float miny = 1e9f, maxy = -1e9f, ox, oy;
                if (scaffold) {
                    if (pi == 0) { /* parede esquerda */
                        minx = b->x; maxx = b->x + 24.0f;
                        miny = b->y; maxy = b->y + 170.0f;
                    } else if (pi == 1) { /* parede direita */
                        minx = b->x + b->w - 24.0f;
                        maxx = b->x + b->w;
                        miny = b->y; maxy = b->y + 170.0f;
                    } else { /* piso */
                        minx = b->x; maxx = b->x + b->w;
                        miny = b->y + 150.0f;
                        maxy = b->y + 170.0f;
                    }
                } else {
                    int nv;
                    const float (*v)[2] =
                        body_poly_verts(g, b, pi, &nv);
                    for (vi = 0; vi < nv; vi++) {
                        float wx, wy;
                        poly_world_vert(b, v, vi, &wx, &wy);
                        if (wx < minx) minx = wx;
                        if (wx > maxx) maxx = wx;
                        if (wy < miny) miny = wy;
                        if (wy > maxy) maxy = wy;
                    }
                    if (maxx < -1e8f) continue;
                }
                ox = (c->x + c->w < maxx ? c->x + c->w : maxx) -
                     (c->x > minx ? c->x : minx);
                oy = (c->y + c->h < maxy ? c->y + c->h : maxy) -
                     (c->y > miny ? c->y : miny);
                if (ox <= 2.0f || oy <= 2.0f) continue;
                /* v226: parede do U so barra caixa vindo de
                 * fora; caixa ja dentro sai empurrada como
                 * antes (fase 4, regressao v165). */
                if (scaffold && pi < 2 &&
                    c->x + c->w * 0.5f > b->x + 24.0f &&
                    c->x + c->w * 0.5f < b->x + b->w - 24.0f)
                    continue;
                if (oy < ox &&
                    c->y + c->h * 0.5f < (miny + maxy) * 0.5f) {
                    c->y = miny - c->h;
                    if (c->vy > 0.0f) c->vy = 0.0f;
                    c->grounded = 1;
                    c->x += b->vx * dt;
                } else if (ox <= oy) {
                    if (c->x + c->w * 0.5f < (minx + maxx) * 0.5f) {
                        c->x = minx - c->w;
                        if (c->vx > 0.0f) c->vx = 0.0f;
                    } else {
                        c->x = maxx;
                        if (c->vx < 0.0f) c->vx = 0.0f;
                    }
                }
            }
            }
        }
    }
    collide_crates_cargo6(g, dt); /* v242 */
    /* v226 (Lucas foto fase 6): caixa que afunda na agua
     * volta ao ponto inicial (antes era irrecuperavel e
     * ele caia na agua tentando recuperar). So quando ja
     * afundou bem e o jogador nao esta em cima/perto. */
    for (i = 0; i < g->level.crate_count; i++) {
        Rb4Crate *c = &g->level.crates[i];
        int si;
        for (si = 0; si < g->level.sensor_count; si++) {
            Rb4Sensor *ws = &g->level.sensors[si];
            if (ws->kind != RB4_SENSOR_WATER) continue;
            if (c->x + c->w < ws->x || c->x > ws->x + ws->w)
                continue;
            if (c->y > ws->y + 60.0f &&
                fabsf(g->px - (c->x + c->w * 0.5f)) > 170.0f) {
                c->x = c->init_x; c->y = c->init_y;
                c->vx = c->vy = 0.0f;
                c->angle = 0.0f; c->ang_vel = 0.0f;
                c->tip_dir = 0; c->water_sad_done = 0;
            }
        }
    }
    if (g->level.crate_count > 0)
        crate_load_mirror(g, &g->level.crates[0]);
}
static void collide_player_crates(Rb4Game *g)
{
    int i;
    for (i = 0; i < g->level.crate_count; i++) {
        crate_load_mirror(g, &g->level.crates[i]);
        collide_player_crate(g);
        crate_store_mirror(g, &g->level.crates[i]);
    }
    if (g->level.crate_count > 0)
        crate_load_mirror(g, &g->level.crates[0]);
}


/* ------------------------------------------------------------------ */
/* Mecanicas especiais v11 (pedra, carrinho, gangorra, catapulta,    */
/* tirolesa, balanco, moinho, martelo, alavanca/ponte, loop)          */
/* ------------------------------------------------------------------ */

/* Superficie de terreno sob (x) perto de y_ref; 1 se achou. */
static int support_y(Rb4Game *g, float x, float y_ref, float *out)
{
    int i, found = 0;
    float best = 0.0f;
    for (i = 0; i < g->level.segment_count; i++) {
        const Rb4Segment *s = &g->level.segments[i];
        float lo, hi, y;
        lo = s->x1 < s->x2 ? s->x1 : s->x2;
        hi = s->x1 < s->x2 ? s->x2 : s->x1;
        if (x < lo || x > hi) continue;
        /* v176 frente C (Lucas fase 3: pedra oscilando p/
         * cima e p/ baixo empurrando): a lombada e feita de
         * segmentos curtos (dx 5-8); o filtro antigo pulava
         * todos, a pedra caia no vao e assentava 30 px p/
         * cima no segmento seguinte. Segmento curto so e
         * parede se for ingreme (|dy| > dx). */
        if (hi - lo < 8.0f && fabsf(s->y2 - s->y1) > hi - lo)
            continue;
        if (hi - lo < 0.01f) continue;
        y = s->y1 + (s->y2 - s->y1) * ((x - s->x1) / (s->x2 - s->x1));
        if (y < y_ref - 140.0f || y > y_ref + 220.0f) continue;
        if (!found || y < best) { best = y; found = 1; }
    }
    if (found && out) *out = best;
    return found;
}

static void crush_enemies_at(Rb4Game *g, float x, float y, float r)
{
    int i;
    for (i = 0; i < g->level.enemy_count; i++) {
        Rb4Enemy *e = &g->level.enemies[i];
        float dx, dy;
        if (!e->alive) continue;
        dx = e->x - x;
        dy = e->y - y;
        if (e->type != RB4_ENEMY_SQUARE &&
            dx * dx + dy * dy < (r + e->w * 0.4f) * (r + e->w * 0.4f)) {
            enemy_defeated(g, e);
        }
    }
}

/* Prancha com suporte derrubavel (fase 2, print completo do Lucas
 * + video 0:58-1:02): horizontal apoiada num suporte de madeira;
 * a bola bate no suporte, ele cai deitado no chao e a prancha gira
 * na dobradica do penhasco ate virar rampa. t = 0..1 da queda.
 * Ponta livre atual da prancha (a dobradica e sp->x,sp->y). */
static void plank_free_end(const Rb4Special *sp, float *ex, float *ey)
{
    /* v37 (Lucas: "a prancha esta atravessando o chao um pouco
     * quando ela cai"): o angulo final antigo punha a linha de
     * colisao (topo da viga) em y2-10=511; somando a espessura
     * de 28 px na perpendicular, o canto inferior da ponta
     * chegava a y=532, enterrado 25 px abaixo do topo visual
     * da grama do vale (y2-14=507). Agora o angulo final e
     * resolvido para o CANTO INFERIOR da ponta apoiar exato
     * sobre a grama (y2-14): ey + 28*cos(ang) = y2-14, com
     * ey = y + w*sin(ang). Fase 2: ang 40,7 -> 32,8 graus,
     * ponta (3164,511) -> (3144,483), canto inferior em 507. */
    float ground = sp->y2 - 14.0f;
    float rr = sqrtf(sp->w * sp->w + 28.0f * 28.0f);
    float s = rr > 1.0f ? (ground - sp->y) / rr : 0.0f;
    float ang;
    if (s > 0.95f) s = 0.95f;
    if (s < 0.0f) s = 0.0f;
    ang = (asinf(s) - atan2f(28.0f, sp->w)) *
          (sp->t > 1.0f ? 1.0f : sp->t);
    if (ang < 0.0f) ang = 0.0f;
    *ex = sp->x - cosf(ang) * sp->w;
    *ey = sp->y + sinf(ang) * sp->w;
}

/* v250 (Lucas: empurrando a pedra fica grudado nela,
 * flutuando, nao consegue sair a menos que pule): na
 * ladeira o terreno (que roda apos collide_specials)
 * empurrava o jogador p/ dentro da pedra grande
 * (centros a 65 px com rr=107 na fase 3) e o contato
 * lateral colava o py no circulo, levantando ele na
 * lateral. Ao soltar/voltar, resepara na horizontal
 * sem mexer no py: ele sai da pedra andando, sem
 * pular. Empurrando p/ a pedra nao resepara -- a
 * penetracao da ladeira e o contato que move a pedra
 * (rota gravada da fase 3 depende; mexer no arrasto
 * de topo/limiar/py quebrava essa rota, medido). */
static void separate_boulder_side(Rb4Game *g)
{
    Rb4Level *lv = &g->level;
    float r = lv->player_radius;
    int i;
    for (i = 0; i < lv->special_count; i++) {
        Rb4Special *sp = &lv->specials[i];
        float dx, dy, rr, d2;
        if (sp->type != RB4_SPECIAL_BOULDER || sp->r <= 50.0f)
            continue;
        dx = g->px - sp->x; dy = g->py - sp->y;
        rr = r + sp->r;
        d2 = dx * dx + dy * dy;
        if (d2 >= rr * rr || dy < -rr * 0.45f) continue;
        if (g->input_axis * dx < -0.3f) continue;
        if (fabsf(dy) >= rr) continue;
        g->px = sp->x + (dx < 0.0f ? -1.0f : 1.0f) *
                sqrtf(rr * rr - dy * dy);
    }
}

/* Colisao do jogador com superficies especiais (chao movel). */
static void collide_specials(Rb4Game *g)
{
    Rb4Level *lv = &g->level;
    float r = lv->player_radius;
    int i;
    for (i = 0; i < lv->special_count; i++) {
        Rb4Special *sp = &lv->specials[i];
        if (sp->type == RB4_SPECIAL_BOULDER) {
            float dx = g->px - sp->x, dy = g->py - sp->y;
            float rr = r + sp->r;
            float d2 = dx * dx + dy * dy;
            /* v161: empurrao segurando a direcao mantem contato
             * a curta distancia (na rampa da 43 o jogador ficava
             * 2px fora do alcance e o disco rolava de volta). */
            if (d2 > 0.01f && (d2 < rr * rr ||
                (lv->id == 14 && sp->r > 50.0f &&
                 d2 < (rr + 10.0f) * (rr + 10.0f) &&
                 dy < -rr * 0.35f && g->vy >= -40.0f) ||
                (d2 < (rr + 16.0f) * (rr + 16.0f) &&
                 (g->grounded ||
                  (sp->r > 50.0f && g->vy > -100.0f)) &&
                 g->input_axis * dx < -0.3f &&
                 dy > -rr * 0.35f))) {
                float d = sqrtf(d2);
                float nx = dx / d, ny = dy / d;
                /* v234: tolerancia de contato no topo da
                 * pedra grande (jogador de pe nela fica a
                 * ~107 px do centro, rr=103, e o servo do
                 * topo desligava a cada quadro). */
                if (((d < rr && (ny < -0.35f ||
                    (ny < -0.12f && g->vy >= -40.0f))) ||
                    (lv->id == 14 && sp->r > 50.0f &&
                     d < rr + 10.0f &&
                     ny < -0.35f && g->vy >= -40.0f))) {
                    /* Em cima da pedra (inclusive pousando no
                     * quadrante superior): fica de pe nela. O
                     * atrito e o freio sob o peso evitam o
                     * comportamento antigo, em que segurar para
                     * o lado fazia o jogador escorregar e a
                     * pedra escapar para o lado oposto; assim
                     * ela serve de degrau, como na fase 3. */
                    if (d < rr || lv->id != 14) {
                        g->px = sp->x + nx * rr;
                        g->py = sp->y + ny * rr;
                    }
                    if (g->vy > 0.0f) g->vy = 0.0f;
                    g->grounded = 1;
                    /* v108 fase 41: em cima, o atrito transfere
                     * o movimento do jogador ao disco (rota do
                     * video: rolar sobre ele). Antes so amortecia
                     * e o empurrao de quadrante ia contra a
                     * parede: disco imovel. */
                    /* v191 (disco 43): jogador cunhado a frente
                     * do disco com embalo freava o disco a zero
                     * (transferencia 0,10/subpasso com vx=0 do
                     * jogador na parede). Transferencia cheia so
                     * rolando sobre ele a favor; contra o embalo,
                     * quase nada. */
                    /* v234 (fase 14 impossivel): a pedra
                     * grande nasce encostada na parede
                     * (x1766 contra a parede 1764), sem
                     * espaco p/ empurrar de lado; a rota
                     * original e rolar SOBRE ela, e o
                     * atrito rola a pedra junto. A
                     * transferencia de 0,03/subpasso com o
                     * arrasto de 0,16 no jogador prendia o
                     * vx dele em ~12 px/s e a pedra andava
                     * ~2 px/s ate ele escorregar pela
                     * frente (medido no harness). Segurando
                     * a direcao sobre a pedra grande, o
                     * mesmo servo pesado do empurrao de
                     * lado (alvo 110 do Lucas, ganho
                     * 0,014/subpasso, proporcional ao
                     * analogico p/ equilibrar em cima);
                     * sem segurar, transferencia antiga. */
                    /* O atrito do contato tambem segura o
                     * jogador sobre a pedra (arrasto forte
                     * p/ a velocidade dela): com 0,16 ele
                     * acelerava pela frente e caia em
                     * ~1 s, sem dar tempo de equilibrar. */
                    /* Servo vale com qualquer eixo (inclusive
                     * equilibrando com eixo pequeno/contrario
                     * em cima): desligar abaixo de 0,3
                     * matava o embalo a cada correcao de
                     * equilibrio. */
                    /* Pouso rapido sobre a pedra (degrau
                     * das fases 3/4/5/12, vx ~656) mantem o
                     * comportamento antigo; o servo so entra
                     * quando o jogador ja esta junto dela. */
                    /* Limitado a fase 14: nas outras pedras
                     * grandes (3/4/5/12, degrau/empurrao de
                     * lado ja aprovados pelo Lucas) o servo
                     * mudava o pouso rapido sobre a pedra e
                     * quebrava as rotas; generalizar so apos
                     * teste no console. */
                    { int rola_topo = lv->id == 14 &&
                          sp->r > 50.0f && ny < -0.35f;
                    if (rola_topo) {
                        /* Peso deslocado p/ frente do centro
                         * tambem rola a pedra (bola sobre
                         * tronco): sem isso o eixo medio de
                         * equilibrio em cima e ~0 e o servo
                         * nunca anda. */
                        float alvo = (g->input_axis * 0.7f +
                                      dx / 70.0f) * 110.0f;
                        if (alvo > 110.0f) alvo = 110.0f;
                        if (alvo < -110.0f) alvo = -110.0f;
                        sp->vx += (alvo - sp->vx) * 0.014f;
                    } else
                    sp->vx += (g->vx - sp->vx) *
                              (sp->r > 50.0f ? 0.03f
                               : ((g->input_axis * sp->vx > 0.0f &&
                                   dx * sp->vx < 0.0f) ||
                                  fabsf(dx) < rr * 0.4f)
                                     ? 0.10f : 0.0f);
                    g->vx += (sp->vx - g->vx) *
                             (rola_topo ? 0.8f : 0.16f);
                    if (rola_topo)
                        /* Atrito estatico do contato: sem
                         * compensar a componente tangencial
                         * da gravidade, o jogador desliza
                         * pela frente da pedra em ~3 s
                         * (medido), mesmo segurando o eixo. */
                        g->vx += lv->gravity * g->gravity_dir *
                                 nx * ny * RB4_FIXED_DT * 0.25f *
                                 0.95f;
                    /* v128: collide_specials roda nos 4
                     * subpassos; sem o 0,25 a bola era carregada
                     * a 4x a velocidade da pedra e caia pela
                     * frente (carrinho ja usava 0,25).
                     * v234: rolando sobre a pedra o arrasto
                     * ja iguala o vx ao dela; somar o carry
                     * contava a velocidade 2x e o jogador
                     * escorregava pela frente em segundos. */
                    if (!rola_topo)
                        g->px += sp->vx * RB4_FIXED_DT * 0.25f;
                    }
                } else if (g->grounded || ny > 0.15f) {
                    /* Empurra a pedra de lado, apoiado no chao
                     * ou encostando na metade inferior dela.
                     * v161 frenteC (disco 43): teto de 240 e
                     * jogador preso no bolso nao venciam a
                     * rampa de 42 graus ate a esteira (rota do
                     * video: empurrar contra a esteira pelas
                     * rampas ate o botao). Segurando a direcao
                     * do empurrao, a forca do jogador leva o
                     * disco a velocidade de empurrao e o
                     * jogador acompanha atras dele, subindo a
                     * rampa junto; sem segurar, empurrao leve
                     * como antes. */
                    float dir = nx > 0.0f ? -1.0f : 1.0f;
                    /* v165 (Lucas: pedra muito "leve", mais
                     * rapida que a caixa): a pedra grande
                     * (ball1 r=75, densidade 1,2-4,0 nos
                     * dados) e pesada -- empurrao alvo
                     * 110 px/s, abaixo do teto da caixa
                     * (150 px/s), e acelera devagar. A esfera
                     * pequena do mundo 3 (r=33, densidade
                     * 0,5-0,75) mantem o empurrao forte do
                     * disco da 43 (rampa/esteira/botao). */
                    float alvo = sp->r > 50.0f ? 110.0f : 430.0f;
                    /* v176 frente C: ganho menor = pedra pesada
                     * (acelera devagar; no plano alvo 110, abaixo
                     * dos 150 da caixa). */
                    float ganho = sp->r > 50.0f ? 0.007f : 0.06f;
                    if (g->input_axis * dir > 0.3f) {
                        if (sp->r > 50.0f) {
                            float sa, sh;
                            if (support_y(g, sp->x, sp->y + sp->r,
                                          &sh) &&
                                support_y(g, sp->x + dir * 40.0f,
                                          sp->y + sp->r, &sa)) {
                                if (sa - sh > 1.0f)
                                    /* Descendo o morro empurrando
                                     * atras dela, o jogador corre
                                     * junto: alvo de embalo. E o
                                     * impulso que vence a lombada;
                                     * no plano/subida sem embalo o
                                     * alvo continua 110. */
                                    alvo = 280.0f;
                                else if (sa - sh < -1.0f &&
                                         dir * sp->vx > 100.0f)
                                    /* Ja com embalo subindo, a
                                     * forca do jogador ajuda; do
                                     * repouso contra a lombada
                                     * nao ajuda (empurrao direto
                                     * nao passa, como no
                                     * original). */
                                    sp->vx += dir * 80.0f *
                                              RB4_FIXED_DT * 0.25f;
                            }
                        }
                        /* So acelera ate a velocidade de
                         * empurrao; momentum de rampa/esteira
                         * acima disso nao e freado. */
                        if (dir * sp->vx < alvo)
                            sp->vx += (dir * alvo - sp->vx) *
                                      ganho;
                    } else if (g->input_axis * dir > 0.3f ||
                               g->vx * dir > 60.0f) {
                        float teto = sp->r > 50.0f ? 110.0f : 240.0f;
                        sp->vx += nx * -260.0f * RB4_FIXED_DT * 4.0f;
                        if (sp->vx > teto) sp->vx = teto;
                        if (sp->vx < -teto) sp->vx = -teto;
                    }
                    /* v178 (frente B 3): jogador parado
                     * encostado nao injeta energia -- a
                     * esfera voltava do bolso, batia nele e
                     * ganhava velocidade de novo, oscilando
                     * sem assentar. So separa (abaixo). */
                    g->px = sp->x + nx * rr;
                    /* v176 frente C: empurrando, o jogador
                     * acompanha a pedra (sem isso ele ficava
                     * p/ tras na subida com embalo e o contato
                     * piscava, ligando/desligando a fisica). */
                    if (sp->r > 50.0f &&
                        g->input_axis * dir > 0.3f)
                        g->px += sp->vx * RB4_FIXED_DT * 0.25f;
                    if (g->input_axis * dir > 0.3f &&
                        ny > -0.35f) {
                        g->py = sp->y + ny * rr;
                        g->grounded = 1;
                        if (g->vy > 0.0f) g->vy = 0.0f;
                    }
                    if (g->vx * nx < 0.0f) g->vx *= 0.4f;
                } else {
                    /* Subindo de pulo ao lado da pedra: so
                     * resolve a sobreposicao, sem empurra-la
                     * para longe nem travar a subida. */
                    float vn = g->vx * nx + g->vy * ny;
                    if (d < rr || lv->id != 14) {
                        g->px = sp->x + nx * rr;
                        g->py = sp->y + ny * rr;
                    }
                    if (vn < 0.0f) {
                        g->vx -= vn * nx;
                        g->vy -= vn * ny;
                    }
                }
            }
        } else if (sp->type == RB4_SPECIAL_CART) {
            float top = sp->y - sp->h * 0.5f;
            if (g->px > sp->x - sp->w * 0.5f - r * 0.4f &&
                g->px < sp->x + sp->w * 0.5f + r * 0.4f &&
                g->vy >= -60.0f &&
                g->py + r > top - 16.0f && g->py + r < top + 56.0f &&
                g->prev_py + r < top + 36.0f) {
                g->py = top - r;
                if (g->vy > 0.0f) g->vy = 0.0f;
                g->grounded = 1;
                if (sp->len <= 400.0f)
                    g->px += sp->vx * RB4_FIXED_DT * 0.25f;
                /* v49 trilho: atrito com a plataforma (sem
                 * carregamento extra, que duplicaria a
                 * velocidade), o jogador nao sai do carrinho. */
                if (sp->len > 400.0f) {
                    /* v50: jogador acompanha o carrinho do
                     * trilho sem correr para fora dele. */
                    g->px += sp->vx * RB4_FIXED_DT * 0.25f;
                    g->px += (sp->x - g->px) * 0.02f;
                    g->vx = sp->vx;
                }
            } else if (circle_rect_overlap(g->px, g->py, r,
                                           sp->x - sp->w * 0.5f, top,
                                           sp->w, sp->h)) {
                float dir = g->px < sp->x ? 1.0f : -1.0f;
                sp->vx += dir * 900.0f * RB4_FIXED_DT * 0.25f;
                if (sp->vx > 220.0f) sp->vx = 220.0f;
                if (sp->vx < -220.0f) sp->vx = -220.0f;
                g->px = sp->x - dir * (sp->w * 0.5f + r);
                if (g->vx * dir < 0.0f) g->vx = sp->vx;
            }
        } else if (sp->type == RB4_SPECIAL_SEESAW) {
            float half = sp->w * 0.5f;
            float ca = cosf(sp->angle), sa = sinf(sp->angle);
            float lx = (g->px - sp->x) * ca + (g->py - sp->y) * sa;
            float ly = -(g->px - sp->x) * sa + (g->py - sp->y) * ca;
            if (fabsf(lx) < half && ly > -r - 18.0f && ly < 6.0f &&
                g->vy >= -80.0f) {
                float wy = sp->y + lx * sa;
                g->py = wy - r;
                if (g->vy > 0.0f) g->vy = 0.0f;
                g->grounded = 1;
            }
        } else if (sp->type == RB4_SPECIAL_RAMP) {
            /* v55: rampa fixa da fase 5 (Lucas: "ela nao e uma
             * gangorra, e uma rampa, por isso ela fica so de um
             * lado"). Superficie da base (x,y, enterrada na
             * grama) a ponta levantada (x2,y2), como no print.
             * Subindo correndo, a velocidade acompanha a
             * inclinacao; ao sair pela ponta o jogador sai
             * lancado para cima (impulso), sem bascular. */
            Rb4Segment sg;
            float cx, cy, dx, dy, d2;
            memset(&sg, 0, sizeof(sg));
            sg.x1 = sp->x; sg.y1 = sp->y;
            sg.x2 = sp->x2; sg.y2 = sp->y2;
            closest_on_segment(g->px, g->py, &sg, &cx, &cy);
            dx = g->px - cx;
            dy = g->py - cy;
            d2 = dx * dx + dy * dy;
            if (d2 < r * r && d2 > 0.01f) {
                float d = sqrtf(d2);
                float nx = dx / d, ny = dy / d;
                if (ny < -0.45f) {
                    float slope = (sp->y2 - sp->y) /
                                  (sp->x2 - sp->x);
                    g->px = cx + nx * r;
                    g->py = cy + ny * r;
                    /* Velocidade ao longo da rampa: mantem o
                     * impulso da descida e ja aponta p/ cima
                     * na ponta (vy negativo subindo). */
                    if (g->vx > 0.0f)
                        g->vy = g->vx * slope;
                    else if (g->vy > 0.0f)
                        g->vy = 0.0f;
                    g->grounded = 1;
                } else if (nx < -0.45f) {
                    /* Batendo na ponta de frente (vindo do vao):
                     * so resolve a sobreposicao, sem prender. */
                    float vn = g->vx * nx + g->vy * ny;
                    g->px = cx + nx * r;
                    g->py = cy + ny * r;
                    if (vn < 0.0f) {
                        g->vx -= vn * nx;
                        g->vy -= vn * ny;
                    }
                }
            }
        } else if (sp->type == RB4_SPECIAL_SWING) {
            float ex = sp->x + sinf(sp->angle) * sp->len;
            float ey = sp->y + cosf(sp->angle) * sp->len;
            if (fabsf(g->px - ex) < (sp->w > 40.0f ?
                                     sp->w * 0.5f : 74.0f) &&
                g->vy >= -60.0f &&
                g->py + r > ey - 16.0f && g->py + r < ey + 46.0f &&
                g->prev_py + r < ey + 24.0f) {
                g->py = ey - r;
                if (g->vy > 0.0f) g->vy = 0.0f;
                g->grounded = 1;
                g->px += sp->ang_vel * sp->len *
                         cosf(sp->angle) * RB4_FIXED_DT * 0.25f;
                g->vx += (sp->ang_vel * sp->len *
                          cosf(sp->angle) - g->vx) * 0.03f;
            }
        } else if (sp->type == RB4_SPECIAL_WINDMILL) {
            int b;
            for (b = 0; b < 4; b++) {
                float a = sp->angle + (float)b * (float)M_PI * 0.5f;
                Rb4Segment sg;
                float cx, cy, dx, dy, d2;
                memset(&sg, 0, sizeof(sg));
                sg.x1 = sp->x;
                sg.y1 = sp->y;
                sg.x2 = sp->x + cosf(a) * sp->r;
                sg.y2 = sp->y + sinf(a) * sp->r;
                closest_on_segment(g->px, g->py, &sg, &cx, &cy);
                dx = g->px - cx;
                dy = g->py - cy;
                d2 = dx * dx + dy * dy;
                if (d2 < r * r && d2 > 0.01f) {
                    float d = sqrtf(d2);
                    float nx = dx / d, ny = dy / d;
                    g->px = cx + nx * r;
                    g->py = cy + ny * r;
                    if (ny < -0.45f) {
                        g->grounded = 1;
                        if (g->vy > 0.0f) g->vy = 0.0f;
                    }
                }
            }
        } else if (sp->type == RB4_SPECIAL_DRAWBRIDGE &&
                   sp->state == 1) {
            /* Ponte baixada: segmento x,y -> x2,y2 com animacao. */
            float t = sp->t > 1.0f ? 1.0f : sp->t;
            Rb4Segment sg;
            float cx, cy, dx, dy, d2;
            memset(&sg, 0, sizeof(sg));
            sg.x1 = sp->x;
            sg.y1 = sp->y;
            sg.x2 = sp->x + (sp->x2 - sp->x) * t;
            sg.y2 = sp->y - (sp->x2 - sp->x) * (1.0f - t) * 0.0f +
                    (sp->y2 - sp->y) * t -
                    (1.0f - t) * fabsf(sp->x2 - sp->x) * 0.85f;
            closest_on_segment(g->px, g->py, &sg, &cx, &cy);
            dx = g->px - cx;
            dy = g->py - cy;
            d2 = dx * dx + dy * dy;
            if (d2 < r * r && d2 > 0.01f) {
                float d = sqrtf(d2);
                float nx = dx / d, ny = dy / d;
                g->px = cx + nx * r;
                g->py = cy + ny * r;
                if (ny < -0.45f) {
                    g->grounded = 1;
                    if (g->vy > 0.0f) g->vy = 0.0f;
                }
            }
        } else if (sp->type == RB4_SPECIAL_PLANK) {
            /* Prancha: superficie da dobradica a ponta livre, nos
             * dois estados (horizontal apoiada / rampa caida). O
             * suporte em pe (state 0) derruba ao ser tocado. */
            Rb4Segment sg;
            float cx, cy, dx, dy, d2, ex, ey;
            plank_free_end(sp, &ex, &ey);
            memset(&sg, 0, sizeof(sg));
            sg.x1 = sp->x; sg.y1 = sp->y;
            sg.x2 = ex; sg.y2 = ey;
            closest_on_segment(g->px, g->py, &sg, &cx, &cy);
            dx = g->px - cx;
            dy = g->py - cy;
            d2 = dx * dx + dy * dy;
            if (d2 < r * r && d2 > 0.01f) {
                float d = sqrtf(d2);
                float nx = dx / d, ny = dy / d;
                g->px = cx + nx * r;
                g->py = cy + ny * r;
                if (ny < -0.45f) {
                    g->grounded = 1;
                    if (g->vy > 0.0f) g->vy = 0.0f;
                }
            }
            if (sp->phase >= 0.90f) {
                /* v37 (foto do Lucas: "a bola tambem esta
                 * atravessando"): o poste deitado no chao do vale
                 * (base sobre a grama em y2-14, espessura 16, topo
                 * em y2-30) nao tinha colisao e a bola andava
                 * enterrada nele e na grama. Agora o topo dele e
                 * superficie pisavel: a bola sobe e anda sobre o
                 * poste deitado, sem enterrar. */
                float leg_x = (sp->x - sp->w) +
                              (sp->len > 1.0f ? sp->len : 36.0f);
                float leg_len = (sp->y2 - 14.0f) - (sp->y + 24.0f);
                memset(&sg, 0, sizeof(sg));
                sg.x1 = leg_x; sg.y1 = sp->y2 - 30.0f;
                sg.x2 = leg_x + leg_len; sg.y2 = sp->y2 - 30.0f;
                closest_on_segment(g->px, g->py, &sg, &cx, &cy);
                dx = g->px - cx;
                dy = g->py - cy;
                d2 = dx * dx + dy * dy;
                if (d2 < r * r && d2 > 0.01f) {
                    /* sobe no poste deitado como degrau */
                    g->py = sg.y1 - r;
                    g->grounded = 1;
                    if (g->vy > 0.0f) g->vy = 0.0f;
                }
            }
            if (sp->state == 0) {
                float leg_x = ex + (sp->len > 1.0f ? sp->len : 36.0f);
                memset(&sg, 0, sizeof(sg));
                sg.x1 = leg_x; sg.y1 = sp->y + 12.0f;
                sg.x2 = leg_x; sg.y2 = sp->y2;
                closest_on_segment(g->px, g->py, &sg, &cx, &cy);
                dx = g->px - cx;
                dy = g->py - cy;
                if (dx * dx + dy * dy < (r + 8.0f) * (r + 8.0f)) {
                    sp->state = 1;
                    g->audio_events |= RB4_SFX_SWITCH;
                }
            }
        }
    }
}

static void update_specials(Rb4Game *g, const Rb4Input *in, float dt)
{
    Rb4Level *lv = &g->level;
    float r = lv->player_radius;
    int i;
    for (i = 0; i < lv->special_count; i++) {
        Rb4Special *sp = &lv->specials[i];
        switch (sp->type) {
        case RB4_SPECIAL_BOULDER: {
            float surf;
            int empurrando = 0;
            float ds_abs = 0.0f;
            /* v75: pedra/esfera original rola, cai, e empurrada
             * e esmaga (antes congelada no schema>=73). */
            sp->vy += lv->gravity * g->gravity_dir * dt;
            if (sp->vy > lv->terminal_velocity)
                sp->vy = lv->terminal_velocity;
            if (sp->vy < -lv->terminal_velocity)
                sp->vy = -lv->terminal_velocity;
            sp->x += sp->vx * dt;
            sp->y += sp->vy * dt;
            sp->angle += sp->vx * dt / (sp->r > 1.0f ? sp->r : 55.0f);
            /* v161: tolerancia de contato proporcional a
             * velocidade -- em rampa a superficie cai mais
             * rapido que a gravidade de um quadro e o disco
             * descolava, perdendo a aceleracao da inclinacao
             * (momentum da 43 nunca chegava ao degrau). */
            if (support_y(g, sp->x, sp->y + sp->r, &surf) &&
                sp->y + sp->r >= surf - 6.0f -
                    fabsf(sp->vx) * dt * 1.2f &&
                sp->vy >= -40.0f) {
                /* Rola acompanhando a inclinacao do terreno. */
                float s2;
                sp->y = surf - sp->r;
                sp->vy = 0.0f;
                sp->grounded = 1;
                /* v112: degrau/parede no lookahead nao e
                 * inclinacao (pedra da 43 lia o piso de cima
                 * e o empurrao era cancelado). */
                if (support_y(g, sp->x + (sp->r > 50.0f ? 20.0f
                                                        : 40.0f),
                              sp->y + sp->r, &s2)) {
                    float sm;
                    /* v176 frente C: inclinacao no ponto de
                     * contato (simetrica +-20), nao so 40 px a
                     * frente -- o lookahead fazia a pedra parada
                     * na depressao rolar p/ tras sozinha e a
                     * gravidade da lombada comecar antes dela.
                     * Disco pequeno (mundo 3) mantem o lookahead
                     * da v161, provado na rampa/esteira da 43. */
                    float ds = sp->r > 50.0f
                        ? (support_y(g, sp->x - 20.0f,
                                     sp->y + sp->r, &sm)
                           ? s2 - sm : (s2 - surf) * 2.0f)
                        : s2 - surf;
                    /* v191 (disco 43, regressao): com embalo
                     * (>330) o disco pequeno sobe o degrau a
                     * frente (45-130 px) ao encostar nele, sem
                     * depender de bater na parede -- o jogador
                     * cunhado entre disco e degrau freava o
                     * disco antes do contato. Empurrando devagar
                     * continua parede (vx baixo nao sobe). */
                    if (sp->r <= 50.0f && fabsf(sp->vx) > 330.0f) {
                        float ahead_x = sp->x +
                            (sp->vx > 0.0f ? sp->r + 30.0f
                                           : -sp->r - 30.0f);
                        float ahead_surf, behind_surf;
                        /* so de chao plano: na rampa o piso a
                         * frente tambem e mais alto, mas e
                         * inclinacao, nao degrau */
                        if (rb4_terrain_surface_y(
                                g, sp->x - (sp->vx > 0.0f ? 40.0f
                                                          : -40.0f),
                                sp->y + sp->r - 140.0f,
                                sp->y + sp->r + 10.0f,
                                &behind_surf) &&
                            fabsf(behind_surf - surf) < 20.0f &&
                            rb4_terrain_surface_y(
                                g, ahead_x, sp->y + sp->r - 140.0f,
                                sp->y + sp->r + 10.0f, &ahead_surf) &&
                            surf - ahead_surf > 45.0f &&
                            surf - ahead_surf < 130.0f) {
                            sp->y = ahead_surf - sp->r;
                            sp->x = ahead_x -
                                (sp->vx > 0.0f ? 12.0f : -12.0f);
                            sp->vx *= 0.82f;
                            sp->grounded = 1;
                        }
                    }
                    /* v191 (disco 43): lookahead lendo o piso
                     * de cima do degrau (ds=-112) virava ladeira
                     * contraria e freava o disco a zero antes do
                     * canto. Degrau nao e inclinacao. */
                    if (sp->r <= 50.0f && fabsf(ds) > 45.0f)
                        ds = 0.0f;
                    ds_abs = fabsf(ds);
                    float fator = 1.0f;
                    if (ds > 60.0f) ds = 60.0f;
                    if (ds < -60.0f) ds = -60.0f;
                    /* v176 frente C (Lucas fase 3: a pedra so
                     * passa da lombada pegando impulso no
                     * morro, como no original): a compensacao
                     * da v166 (fator 0,12 + teto 110) forcava a
                     * subida no empurrao direto. Agora a forca
                     * do jogador compensa so parte da gravidade
                     * da inclinacao (0,45): direto do repouso
                     * ela para na lombada; com embalo da
                     * descida (alvo 280 empurrando morro abaixo
                     * + forca na subida) passa. Sem teto em
                     * contato: teto matava o embalo. */
                    if (sp->r > 50.0f) {
                        float dxp = g->px - sp->x;
                        float dyp = g->py - sp->y;
                        float rr = r + sp->r;
                        if (dxp * dxp + dyp * dyp <
                                (rr + 16.0f) * (rr + 16.0f) &&
                            dyp > -rr * 0.35f &&
                            g->input_axis * dxp < -0.3f) {
                            fator = 0.45f;
                            empurrando = 1;
                        }
                        /* v234 (fase 14): rolando sobre a
                         * pedra segurando a direcao tambem
                         * e empurrao -- sem isso a zona
                         * morta abaixo zerava o vx < 12 a
                         * cada quadro e o servo do topo
                         * nunca saia do lugar. A compensacao
                         * de inclinacao (fator 0,2) vale
                         * tambem no topo: sem ela a pedra
                         * travava no ressalto de 23 px da
                         * estrutura apos a tabua (ds=-23
                         * vencia o servo). */
                        if (lv->id == 14 &&
                            dxp * dxp + dyp * dyp <
                                (rr + 16.0f) * (rr + 16.0f) &&
                            dyp <= -rr * 0.35f) {
                            fator = 0.2f;
                            empurrando = 1;
                        }
                    }
                    sp->vx += ds / 40.0f *
                              lv->gravity * 0.55f * dt * fator;
                }
                /* v161: resistencia de rolamento baixa
                 * (0,9992/quadro); 0,996 matava o momentum
                 * de rampa e o disco da 43 nao subia o
                 * degrau do bolso vindo da esteira. */
                sp->vx *= sp->r > 50.0f ? 0.998f : 0.9992f; /* v165 */
                /* v178 (frente B 2/3): em baixa velocidade e
                 * sem empurrao, resistencia de verdade --
                 * a esfera oscilava no bolso da 43 (vx +-41
                 * por 18 s) com 0,9992/quadro. Com embalo
                 * (>=70, rota da esteira/degrau) nao muda. */
                if (!empurrando && fabsf(sp->vx) < 70.0f) {
                    float k = sp->r > 50.0f ? 0.3f : 1.2f; /* pedra: 0,8 quebrava o impulso da lombada (v176C) */
                    sp->vx *= 1.0f - k * dt;
                    if (fabsf(sp->vx) < 12.0f && ds_abs < 8.0f)
                        sp->vx = 0.0f;
                }
                /* v176 frente C: a zona morta zerava vx todo
                 * quadro -- na lombada isso virava avanco
                 * lento forcado (o servo empurrava um pouco
                 * antes da gravidade cancelar) e no morro
                 * impedia a pedra solta de rolar de volta.
                 * So para de verdade no plano e sem empurrao. */
                if (fabsf(sp->vx) < 4.0f &&
                    (sp->r <= 50.0f ||
                     (!empurrando && ds_abs < 1.5f)))
                    sp->vx = 0.0f;
            } else {
                int j;
                sp->grounded = 0;
                for (j = 0; j < lv->body_count; j++) {
                    Rb4Body *b = &lv->bodies[j];
                    float hw, hh, top;
                    if (b->sensor || b->kind == RB4_BODY_BUTTON)
                        continue;
                    if (sp->cat && b->cat &&
                        !((sp->cat & b->mask) && (b->cat & sp->mask)))
                        continue;
                    body_half_g(g, b, &hw, &hh);
                    top = b->y - hh * g->gravity_dir;
                    /* v234 (fase 14): corpo inclinado (tabua-
                     * ponte assentada a ~25 graus) apoia pela
                     * superficie na posicao da pedra, nao
                     * pelo topo da caixa envolvente, que fica
                     * ~75 px acima da superficie no centro e
                     * a pedra atravessava a tabua. */
                    if (lv->id == 14 && b->w > b->h * 2.0f &&
                        fabsf(b->angle) > 1.0f &&
                        fabsf(b->angle) < 80.0f) {
                        float ar = b->angle * 0.01745329f;
                        top = b->y + (sp->x - b->x) * tanf(ar) -
                              g->gravity_dir * b->h * 0.5f /
                                  cosf(ar);
                    }
                    /* v234 (fase 14): a tabua-ponte sobre o
                     * fosso tem o topo 27 px acima do chao;
                     * rolando do chao p/ ela, o fundo da
                     * pedra fica 29 px abaixo do topo da
                     * tabua e a janela de 26 nao apoiava --
                     * a pedra caia no fosso atravessando a
                     * tabua. Na tabua inclinada a penetracao chega a ~73 px na ponta esquerda; janela de 85 apoia e a subida gradual abaixo poe a pedra sobre a superficie. */
                    if (fabsf(sp->x - b->x) < hw + sp->r * 0.5f &&
                        (sp->y + sp->r * g->gravity_dir - top) *
                                g->gravity_dir >= -8.0f &&
                        (sp->y + sp->r * g->gravity_dir - top) *
                                g->gravity_dir < (lv->id == 14 ? 85.0f : 26.0f) &&
                        sp->vy * g->gravity_dir >= -40.0f) {
                        /* Sobe gradual p/ a superficie (a
                         * pedra sobe a ponta da tabua sem
                         * teleporte de ~38 px). */
                        { float alvo_y = top -
                              sp->r * g->gravity_dir;
                          float dy = (alvo_y - sp->y) *
                                     g->gravity_dir;
                          if (lv->id == 14 && dy < -4.0f)
                              dy = -4.0f;
                          sp->y += dy * g->gravity_dir; }
                        sp->vy = 0.0f;
                        sp->grounded = 1;
                        sp->vx *= 0.985f;
                        if (fabsf(sp->vx) < 4.0f) sp->vx = 0.0f;
                        sp->x += b->x - b->prev_x;
                        break;
                    }
                }
            }
            /* Caixa empurra/e empurrada pela pedra. */
            {
                int j;
                for (j = 0; j < lv->crate_count; j++) {
                    Rb4Crate *c = &lv->crates[j];
                    float cx = clampf(sp->x, c->x, c->x + c->w);
                    float cy = clampf(sp->y, c->y, c->y + c->h);
                    float dx = sp->x - cx, dy = sp->y - cy;
                    if (dx * dx + dy * dy < sp->r * sp->r &&
                        fabsf(dx) > 1.0f) {
                        float dir = dx > 0.0f ? 1.0f : -1.0f;
                        if (fabsf(sp->vx) > 50.0f)
                            c->vx += sp->vx * 0.6f * dt * 8.0f;
                        else
                            sp->vx += dir * 120.0f * dt;
                    }
                }
            }
            /* Parede (v34): a pedra para encostada na parede em
             * vez de entrar nela e espremer o jogador no canto
             * pedra+parede+chao (foto do Lucas na fase 3). */
            {
                int j;
                for (j = 0; j < lv->segment_count; j++) {
                    const Rb4Segment *s = &lv->segments[j];
                    float cx, cy, dx, dy, d2;
                    if (fabsf(s->y2 - s->y1) <
                        fabsf(s->x2 - s->x1) * 1.2f)
                        continue;               /* superficie */
                    /* v161: labio curto (ponta da esteira da
                     * 43, 15px) nao e parede p/ o disco. */
                    if (fabsf(s->y2 - s->y1) < sp->r * 0.8f &&
                        fabsf(s->x2 - s->x1) < sp->r * 0.8f)
                        continue;
                    closest_on_segment(sp->x, sp->y, s, &cx, &cy);
                    dx = sp->x - cx;
                    dy = sp->y - cy;
                    d2 = dx * dx + dy * dy;
                    if (d2 >= sp->r * sp->r || d2 < 0.01f) continue;
                    /* v100: canto de degrau no nivel do chao nao
                     * e parede (disco 41 preso no entalhe). */
                    if (cy >= sp->y + sp->r - 3.0f) continue;
                    /* v161 frenteC (disco 43): degrau mais alto
                     * que o raio so e vencido com momentum de
                     * rampa/esteira, como no original: a
                     * energia cinetica vira subida pelo canto.
                     * Empurrando devagar continua parede. */
                    if (sp->grounded && fabsf(sp->vx) > 330.0f &&
                        ((sp->vx > 0.0f && dx < 0.0f) ||
                         (sp->vx < 0.0f && dx > 0.0f))) {
                        float canto = s->y1 < s->y2 ? s->y1 : s->y2;
                        float degrau = (sp->y + sp->r) - canto;
                        float subida = (sp->vx * sp->vx) /
                                       (2.0f * lv->gravity);
                        /* v191 (regressao disco 43): degrau de
                         * 112 px com subida energetica de ~51 px
                         * a 430 px/s nunca passava; a energia do
                         * embalo + empurrao do jogador atras
                         * vence o canto. Empurrando devagar do
                         * bolso o vx fica ~93 (parede zera a cada
                         * quadro) e continua parede. So esfera
                         * pequena, degrau ate 130 px. */
                        if (degrau > sp->r && sp->r <= 50.0f &&
                            degrau < 130.0f &&
                            degrau < subida * 2.6f) {
                            sp->y = canto - sp->r;
                            sp->vx *= 0.82f;
                            continue;
                        }
                    }
                    if (dx < 0.0f) {
                        float rest = sp->r * sp->r - dy * dy;
                        sp->x = cx - (rest > 0.0f ? sqrtf(rest)
                                                  : 0.0f);
                        if (sp->vx > 0.0f) sp->vx = 0.0f;
                    } else if (dx > 0.0f) {
                        float rest = sp->r * sp->r - dy * dy;
                        sp->x = cx + (rest > 0.0f ? sqrtf(rest)
                                                  : 0.0f);
                        if (sp->vx < 0.0f) sp->vx = 0.0f;
                    }
                }
            }
            /* v178 (frente B 2): teto duro de velocidade.
             * Pedra grande: 300 (alvo de empurrao 110, 280
             * com embalo de morro p/ a lombada -- decisao
             * do Lucas; medido 284 descendo). Esfera: 430
             * (alvo da rota rampa/esteira da 43; medido
             * 375). Sem teto, ladeira longa disparava. */
            {
                float teto = sp->r > 50.0f ? 300.0f : 430.0f;
                if (sp->vx > teto) sp->vx = teto;
                if (sp->vx < -teto) sp->vx = -teto;
            }
            if (fabsf(sp->vx) > 60.0f)
                crush_enemies_at(g, sp->x, sp->y, sp->r * 0.9f);
            /* v108: disco/pedra perdida fora da fase volta ao
             * inicio (41-44: caia para sempre, softlock brando). */
            if (sp->y > lv->height + 120.0f || /* v112: 44 assentava abaixo */
                sp->y < -600.0f || sp->x < -240.0f ||
                sp->x > lv->width + 240.0f) {
                sp->x = sp->init_x; sp->y = sp->init_y;
                sp->vx = 0.0f; sp->vy = 0.0f;
            }
            break;
        }
        case RB4_SPECIAL_CART: {
            float surf;
            if (sp->len > 400.0f) {
                /* v49 (fase 5): carrinho sobre trilho. Anda so
                 * na horizontal, preso a pista (centro entre
                 * y2 e x2; len = comprimento da pista, maior a
                 * pedido do Lucas). O jogador em cima propulsa
                 * com o eixo, como no original. */
                float top = sp->y - sp->h * 0.5f;
                if (fabsf(g->px - sp->x) < sp->w * 0.5f + r &&
                    fabsf(g->py + r - top) < 8.0f)
                    sp->vx += in->axis * 900.0f * dt;
                sp->vx *= 0.995f;
                if (sp->vx > 340.0f) sp->vx = 340.0f;
                if (sp->vx < -340.0f) sp->vx = -340.0f;
                sp->x += sp->vx * dt;
                if (sp->x < sp->y2) { sp->x = sp->y2; sp->vx = 0.0f; }
                if (sp->x > sp->x2) { sp->x = sp->x2; sp->vx = 0.0f; }
                sp->y = sp->init_y;
                sp->vy = 0.0f;
                sp->grounded = 1;
                break;
            }
            sp->vy += lv->gravity * dt;
            sp->x += sp->vx * dt;
            sp->y += sp->vy * dt;
            if (support_y(g, sp->x, sp->y + sp->h * 0.5f, &surf) &&
                sp->y + sp->h * 0.5f >= surf - 6.0f && sp->vy >= -40.0f) {
                float s2;
                sp->y = surf - sp->h * 0.5f;
                sp->vy = 0.0f;
                sp->grounded = 1;
                if (support_y(g, sp->x + 50.0f,
                              sp->y + sp->h * 0.5f, &s2))
                    sp->vx += (s2 - surf) * 1.6f * dt * 10.0f;
                sp->vx *= 0.99f;
                if (fabsf(sp->vx) < 4.0f) sp->vx = 0.0f;
            } else {
                sp->grounded = 0;
            }
            /* v50: carrinho nao atravessa parede/penhasco e
             * tomba ao ser empurrado, como no original. */
            {
                int j;
                for (j = 0; j < lv->segment_count; j++) {
                    const Rb4Segment *sg = &lv->segments[j];
                    float sdx = fabsf(sg->x2 - sg->x1);
                    float sdy = fabsf(sg->y2 - sg->y1);
                    if (sdy < sdx * 1.2f) continue;
                    if (!segment_intersects_rect(
                            sg, sp->x - sp->w * 0.5f + 2.0f,
                            sp->y - sp->h * 0.5f + 2.0f,
                            sp->w - 4.0f, sp->h - 4.0f))
                        continue;
                    if (sp->vx > 0.0f)
                        sp->x = (sg->x1 < sg->x2 ? sg->x1 : sg->x2) -
                                sp->w * 0.5f;
                    else if (sp->vx < 0.0f)
                        sp->x = (sg->x1 > sg->x2 ? sg->x1 : sg->x2) +
                                sp->w * 0.5f;
                    sp->vx = 0.0f;
                }
                sp->ang_vel += (18.0f *
                                (clampf(sp->vx * 0.00045f,
                                        -0.10f, 0.10f) - sp->angle) -
                                6.0f * sp->ang_vel) * dt;
                sp->angle += sp->ang_vel * dt;
            }
            break;
        }
        case RB4_SPECIAL_SEESAW: {
            /* Gangorra das outras fases: inclina com o peso.
             * A fase 5 nao usa mais (v55: e rampa fixa). */
            float target = 0.0f;
            float half = sp->w * 0.5f;
            if (fabsf(g->px - sp->x) < half &&
                fabsf(g->py - sp->y) < 90.0f && g->grounded) {
                float ratio = clampf((g->px - sp->x) / half,
                                     -1.0f, 1.0f);
                target = ratio * 0.30f;
            }
            sp->ang_vel += (26.0f * (target - sp->angle) -
                            5.0f * sp->ang_vel) * dt;
            sp->angle += sp->ang_vel * dt;
            break;
        }
        case RB4_SPECIAL_RAMP:
            /* Rampa fixa: nada a atualizar, nao bascula. */
            break;
        case RB4_SPECIAL_CATAPULT: {
            float dx = g->px - sp->x;
            float dy = g->py - sp->y;
            if (sp->t > 0.0f) sp->t -= dt;
            if (dx * dx + dy * dy < 78.0f * 78.0f && sp->t <= 0.0f) {
                g->vx = sp->vx != 0.0f ? sp->vx : 680.0f;
                g->vy = sp->vy != 0.0f ? sp->vy : -980.0f;
                g->grounded = 0;
                sp->t = 1.2f;
                sp->state = 1;
                g->audio_events |= RB4_SFX_SPRING;
            } else if (sp->t <= 0.0f) {
                sp->state = 0;
            }
            break;
        }
        case RB4_SPECIAL_ZIPLINE: {
            if (g->riding_special == i) {
                float dx = sp->x2 - sp->x;
                float dy = sp->y2 - sp->y;
                float len = sqrtf(dx * dx + dy * dy);
                float speed = sp->period > 10.0f ? sp->period : 520.0f;
                sp->t += (len > 1.0f ? speed * dt / len : 1.0f);
                if (in->jump_pressed || sp->t >= 1.0f) {
                    g->riding_special = -1;
                    g->vx = len > 1.0f ? dx / len * speed * 0.8f : 0.0f;
                    g->vy = in->jump_pressed
                                ? -lv->jump_velocity * 0.85f
                                : (len > 1.0f ? dy / len * speed * 0.5f
                                              : 0.0f);
                } else {
                    g->px = sp->x + dx * sp->t;
                    g->py = sp->y + dy * sp->t + r + 26.0f;
                    g->vx = len > 1.0f ? dx / len * speed : 0.0f;
                    g->vy = 0.0f;
                    g->grounded = 0;
                }
            } else if (g->riding_special < 0) {
                float dx = g->px - sp->x;
                float dy = (g->py - r - 26.0f) - sp->y;
                if (dx * dx + dy * dy < 84.0f * 84.0f) {
                    g->riding_special = i;
                    sp->t = 0.0f;
                    g->audio_events |= RB4_SFX_SWITCH;
                }
            }
            break;
        }
        case RB4_SPECIAL_SWING: {
            float acc = -(lv->gravity / (sp->len > 10.0f ? sp->len
                                                         : 220.0f)) *
                        sinf(sp->angle);
            /* Jogador no balanco bombeia com o eixo. */
            float ex = sp->x + sinf(sp->angle) * sp->len;
            float ey = sp->y + cosf(sp->angle) * sp->len;
            if (fabsf(g->px - ex) <
                    (sp->w > 40.0f ? sp->w * 0.6f : 80.0f) &&
                fabsf(g->py + r - ey) < 42.0f) {
                acc += in->axis * 9.5f;
                g->vx *= 0.70f;  /* bombeia sem sair do assento */
                g->px += (ex - g->px) * 0.01f;
            }
            sp->ang_vel += acc * dt;
            sp->ang_vel *= 0.998f;
            sp->angle += sp->ang_vel * dt;
            if (sp->angle > 0.78f) { sp->angle = 0.78f; sp->ang_vel = 0.0f; }
            if (sp->angle < -0.78f) { sp->angle = -0.78f; sp->ang_vel = 0.0f; }
            break;
        }
        case RB4_SPECIAL_WINDMILL: {
            float period = sp->period > 0.5f ? sp->period : 7.0f;
            sp->angle += dt * 2.0f * (float)M_PI / period;
            break;
        }
        case RB4_SPECIAL_HAMMER: {
            float period = sp->period > 0.5f ? sp->period : 3.2f;
            float hx, hy, dx, dy;
            sp->angle = sinf(g->level_t * 2.0f * (float)M_PI / period +
                             sp->phase) * 1.05f;
            hx = sp->x + sinf(sp->angle) * sp->len;
            hy = sp->y + cosf(sp->angle) * sp->len;
            dx = g->px - hx;
            dy = g->py - hy;
            if (dx * dx + dy * dy < (r + 44.0f) * (r + 44.0f))
                damage_player(g, g->px < hx ? -1.0f : 1.0f);
            break;
        }
        case RB4_SPECIAL_LEVER: {
            if (!sp->state && fabsf(g->px - sp->x) < 56.0f &&
                fabsf(g->py - sp->y) < 90.0f) {
                int j;
                sp->state = 1;
                g->audio_events |= RB4_SFX_SWITCH;
                for (j = 0; j < lv->special_count; j++)
                    if (lv->specials[j].type ==
                            RB4_SPECIAL_DRAWBRIDGE &&
                        lv->specials[j].id == sp->id)
                        lv->specials[j].state = 1;
                for (j = 0; j < lv->gate_count; j++)
                    if (lv->gates[j].id == sp->id)
                        lv->gates[j].open = 1;
            }
            break;
        }
        case RB4_SPECIAL_DRAWBRIDGE: {
            if (sp->state == 1 && sp->t < 1.0f) {
                sp->t += dt * 0.7f;
                if (sp->t > 1.0f) sp->t = 1.0f;
            }
            break;
        }
        case RB4_SPECIAL_PLANK: {
            /* Suporte derrubado: prancha cai girando na dobradica
             * ate a ponta encostar no chao do vale (rampa).
             * phase = queda do poste (0 em pe, 1 deitado); ele
             * nao se levanta mais depois de derrubado.
             *
             * v36 (foto do Lucas): depois de cair, a prancha
             * fecha um triangulo com a parede e o chao e o
             * jogador que ficou embaixo dela fica preso no canto.
             * Agora ele consegue MOVE-LA: empurrando por baixo
             * (andando contra a parte de baixo dela, ou pulando
             * nela), a prancha sobe girando na dobradica e abre
             * passagem sob a ponta livre. Enquanto o jogador
             * esta embaixo, ela fica apoiada nele (nao cai de
             * volta); quando ele sai, ela cai de novo e volta a
             * ser a rampa de subida ao plato. */
            if (sp->state == 0 && lv->id == 4 && lv->has_crate) {
                float cx = g->crate_x + lv->crate_w * 0.5f;
                if (cx < sp->x - sp->w - 10.0f ||
                    g->crate_y + lv->crate_h > sp->y + 30.0f)
                    sp->state = 1;
            }
            if (sp->state == 1) {
                sp->t += dt * 1.25f;
                sp->phase += dt * 1.6f;
                if (sp->phase > 1.0f) sp->phase = 1.0f;
                if (sp->t >= 1.0f) {
                    sp->t = 1.0f;
                    sp->state = 2;
                }
            } else if (sp->state == 2) {
                float ex, ey, line_y, cx, cy, dx, dy;
                Rb4Segment sg;
                int under, pushing;
                sp->phase = 1.0f;
                plank_free_end(sp, &ex, &ey);
                /* Altura da prancha sobre o jogador. */
                line_y = sp->x > ex
                    ? sp->y + (ey - sp->y) *
                          (sp->x - g->px) / (sp->x - ex)
                    : sp->y;
                under = g->px > ex + 16.0f &&
                        g->px < sp->x + 10.0f &&
                        g->py > line_y + r * 0.4f;
                memset(&sg, 0, sizeof(sg));
                sg.x1 = sp->x; sg.y1 = sp->y;
                sg.x2 = ex; sg.y2 = ey;
                closest_on_segment(g->px, g->py, &sg, &cx, &cy);
                dx = g->px - cx;
                dy = g->py - cy;
                pushing = under &&
                    (in->axis < -0.2f ||
                     (dx * dx + dy * dy <
                          (r + 30.0f) * (r + 30.0f) &&
                      g->vy < -40.0f));
                if (pushing) {
                    /* Empurra a construcao para cima (ate t=0,30:
                     * a ponta livre sobe bem acima da bola). */
                    sp->t -= dt * 0.8f;
                    if (sp->t < 0.30f) sp->t = 0.30f;
                } else if (!under && sp->t < 1.0f) {
                    sp->t += dt * 1.25f;
                    if (sp->t > 1.0f) sp->t = 1.0f;
                }
                /* under sem empurrar: fica apoiada no jogador. */
            }
            break;
        }
        case RB4_SPECIAL_LOOP: {
            float rr = sp->r > 40.0f ? sp->r : 150.0f;
            if (g->riding_special == i) {
                sp->angle += dt * 3.4f;
                g->px = sp->x + sinf(sp->angle) * (rr - r);
                g->py = sp->y + cosf(sp->angle) * (rr - r);
                g->angle += dt * 3.4f;
                g->grounded = 1;
                if (sp->angle >= 2.0f * (float)M_PI) {
                    g->riding_special = -1;
                    g->vx = lv->max_speed;
                    g->vy = 0.0f;
                    sp->angle = 0.0f;
                }
            } else if (g->riding_special < 0 &&
                       fabsf(g->vx) > 240.0f &&
                       fabsf(g->px - sp->x) < 60.0f &&
                       fabsf((g->py + r) - (sp->y + rr)) < 60.0f) {
                g->riding_special = i;
                sp->angle = 0.0f;
            }
            break;
        }
        default:
            break;
        }
    }
}

static void step_gameplay(Rb4Game *g, const Rb4Input *in, float dt)
{
    Rb4Level *lv = &g->level;
    int sub, i;
    const int substeps = 4;               /* 1/240 s (v68) */
    float sdt = dt / (float)substeps;

    g->time_s += dt;
    g->level_t += dt;
    /* v166: particulas pretas de inimigo derrotado */
    {
        int i;
        for (i = 0; i < 96; i++) {
            if (g->blk_life[i] <= 0.0f) continue;
            g->blk_life[i] -= dt;
            g->blk_px[i] += g->blk_vx[i] * dt;
            g->blk_py[i] += g->blk_vy[i] * dt;
            g->blk_vy[i] += 600.0f * dt * g->gravity_dir;
            g->blk_vx[i] *= 0.98f;
        }
    }
    /* v165: animacao de morte (serra: anjo sobe voando um
     * pouco, particulas brancas do contato). Mundo congela;
     * respawn/game over no fim. */
    if (g->death_t > 0.0f) {
        int i;
        /* v193: proximidade/cara congeladas durante a morte
         * vazavam loop de serra/esteira no anjo e cara de medo
         * 1 frame no respawn. Zera na morte (instant_death) e
         * mantem zerado na animacao/respawn. */
        g->saw_near = 0.0f;
        g->conveyor_near = 0.0f;
        g->abyss_face = 0;
        g->death_t -= dt;
        if (g->death_kind == RB4_DEATH_SAW) {
            /* v202 (Lucas): animacao mais rapida (0,9 s;
             * v201: 1,1 s) e anjo subindo mais um pouco
             * (~55 px no total; v201: ~45), mantendo
             * particulas e anjo transparente surgindo
             * JUNTOS, anjo ficando opaco -- acelerando
             * de 22 a 75 px/s. As particulas acompanham
             * o anjo: recebem o mesmo deslocamento. */
            float el = 0.9f - g->death_t;
            float f = el / 0.45f;
            float dy;
            if (f > 1.0f) f = 1.0f;
            if (f < 0.0f) f = 0.0f;
            dy = -(22.0f + 53.0f * f) * dt * g->gravity_dir;
            g->death_y += dy;
            for (i = 0; i < 24; i++) g->death_py[i] += dy;
        }
        else if (g->death_kind == RB4_DEATH_ABYSS) {
            /* v166: gravidade lunar mundo 4 (Lucas).
             * v193: mesmo arrasto/terminal do gameplay (v102/
             * v191) -- sem ele a animacao acelerava a ~2809
             * px/s (lunar ~1456, terminal ~576). So visual. */
            float limiar = g->level.world == 4 ? 380.0f : 760.0f;
            g->vy += g->level.gravity *
                     (g->level.world == 4 ? 0.5f : 1.0f) *
                     dt * g->gravity_dir;
            /* sem gate de schema: fase 1 (schema antigo) tambem
             * nao acelera a animacao alem da terminal visual */
            if (g->vy * g->gravity_dir > limiar) {
                float excess = g->vy * g->gravity_dir - limiar;
                float k = 4.5f * dt;
                if (k > 1.0f) k = 1.0f;
                g->vy -= excess * k * g->gravity_dir;
            }
            if (g->vy > g->level.terminal_velocity)
                g->vy = g->level.terminal_velocity;
            if (g->vy < -g->level.terminal_velocity)
                g->vy = -g->level.terminal_velocity;
            g->death_y += g->vy * dt;
            g->death_x += g->vx * dt;
        }
        /* laser: eletrocutada treme no lugar (sem anjo) */
        g->px = g->death_x +
                (g->death_kind == RB4_DEATH_LASER
                     ? ((int)(g->level_t * 40.0f) % 2 ? 4.0f : -4.0f)
                     : 0.0f);
        g->py = g->death_y;
        for (i = 0; i < 24; i++) {
            g->death_px[i] += g->death_pvx[i] * dt;
            g->death_py[i] += g->death_pvy[i] * dt;
            if (g->death_kind == RB4_DEATH_SAW) {
                /* v199 (Lucas): particulas acompanham o
                 * anjo -- explosao inicial freia forte e
                 * quem carrega e o deslocamento do anjo
                 * (acima), sem disparar p/ cima sozinhas. */
                g->death_pvx[i] *= 0.94f;
                g->death_pvy[i] *= 0.94f;
            } else {
                g->death_pvy[i] -= 30.0f * dt; /* sobem e somem */
                g->death_pvx[i] *= 0.98f;
            }
        }
        if (g->death_t <= 0.0f) {
            g->death_t = 0.0f;
            if (g->lives > 0) {
                respawn_after_fall(g);
                g->state = RB4_STATE_JOGANDO;
            } else {
                g->lives = 0;
                g->state = RB4_STATE_GAMEOVER;
            }
        }
        update_camera(g);
        return;
    }
    /* v75: afogando - animacao/splash antes de perder
     * 1 vida e voltar ao checkpoint (v242, Lucas). */
    if (g->drown_t > 0.0f) {
        /* v167: sair da agua (embalo leva p/ fora do sensor)
         * ou ganhar apoio cancela o afogamento, em vez de
         * morrer 0,65 s depois ja fora dela. */
        {
            int na_agua = 0, wi;
            float superficie = g->drown_surface_y;
            for (wi = 0; wi < lv->sensor_count && !na_agua; wi++)
                if (lv->sensors[wi].kind == RB4_SENSOR_WATER &&
                    sensor_inside(g, &lv->sensors[wi], 0.75f)) {
                    na_agua = 1;
                    superficie = lv->sensors[wi].y - 18.0f;
                }
            for (wi = 0; wi < lv->hazard_count && !na_agua; wi++) {
                Rb4Hazard *h = &lv->hazards[wi];
                if (h->type == RB4_HAZARD_WATER &&
                    circle_rect_overlap(g->px, g->py,
                                        lv->player_radius * 0.8f,
                                        h->x + 5.0f, h->y + 5.0f,
                                        h->w - 10.0f, h->h - 10.0f)) {
                    na_agua = 1;
                    superficie = h->y;
                }
            }
            /* v178: pousar no fundo submerso nao cancela. */
            if (!na_agua || water_support_safe(g, superficie)) {
                g->drown_t = 0.0f;
                g->death_kind = RB4_DEATH_NONE;
                /* segue o passo normal abaixo */
            }
        }
    }
    if (g->drown_t > 0.0f) {
        /* v81: afoga NA SUPERFICIE (boia/splash), sem afundar
         * atraves da terra como nos videos v80. */
        float alvo = g->drown_surface_y +
                     lv->player_radius * 0.30f +
                     sinf(g->level_t * 9.0f) * 5.0f;
        g->drown_t -= dt;
        /* v82: afogar nao e nadar -- embalo morre rapido. */
        g->vx *= 0.78f;
        g->px += g->vx * dt;
        g->py += (alvo - g->py) * (dt * 7.0f > 1.0f ? 1.0f
                                                     : dt * 7.0f);
        g->vy = 0.0f;
        g->saw_near = 0.0f; /* v193: idem esteira/cara */
        g->conveyor_near = 0.0f;
        g->abyss_face = 0;
        if (g->drown_t <= 0.0f) {
            g->drown_t = 0.0f;
            g->deaths++;
            /* v242 (Lucas): lago perde apenas 1 vida e
             * volta ao checkpoint; sem vidas, game over
             * (volta ao inicio da fase, v166). */
            g->lives--;
            g->audio_events |= RB4_SFX_ANGEL; /* v103 */
            if (g->lives > 0) {
                respawn_after_fall(g);
                g->state = RB4_STATE_JOGANDO;
            } else {
                g->lives = 0;
                g->state = RB4_STATE_GAMEOVER;
            }
        }
        update_camera(g);
        return;
    }
    update_moving(g, dt);
    g->input_axis = in->axis;
    if (in->jump_pressed) g->jump_buffer_timer = lv->jump_buffer_s;
    else if (g->jump_buffer_timer > 0.0f) g->jump_buffer_timer -= dt;
    if (g->grounded) { g->coyote_timer = lv->coyote_s; g->jumped_air = 0; }
    else if (g->coyote_timer > 0.0f) g->coyote_timer -= dt;

    /* Horizontal. v81 (momentum, fases schema>=73): segurar a
     * direcao NAO corta vx acima do maximo (embalo de ladeira/
     * speedUp/esteira/mola se mantem, decaindo suave).
     * v217 (Lucas: "sempre que tenta frear a bolinha nao
     * consegue... passa reto porque nao freia"): no original
     * (LiveObject::update) apertar o lado contrario no chao
     * aplica a forca de chao inteira (35,8) + torque (5,7) +
     * atrito, parando da velocidade maxima (11) em ~0,5 s;
     * aqui frear com a aceleracao normal levava ~1,0 s.
     * Freio ativo no chao = 1,92x a aceleracao da fase
     * acima de 35% da velocidade maxima; abaixo disso a
     * aceleracao normal manda (empurrar pedra/caixa e
     * subir morro nao podem travar: v176), sqrt analogico
     * p/ meio empurrao ja frear; ao cruzar zero para no
     * ponto e so no passo seguinte comeca a voltar.
     * Aceleracao a favor, teto, pulo e ar intactos. */
    if (in->axis != 0.0f) {
        float accel = g->grounded ? lv->ground_accel : lv->air_accel;
        /* v217: soltar logo depois de correr rapido freia
         * forte; idle empurrado por cargo/morro nao (v178/
         * v176: freio ao soltar sem intencao travava). */
        if (g->grounded && fabsf(g->vx) > 0.5f * lv->max_speed &&
            ((in->axis > 0.0f && g->vx > 0.0f) ||
             (in->axis < 0.0f && g->vx < 0.0f)))
            g->brake_release_t = 1.0f;
        if (g->grounded && fabsf(g->vx) > 0.35f * lv->max_speed &&
            ((in->axis > 0.0f && g->vx < 0.0f) ||
             (in->axis < 0.0f && g->vx > 0.0f))) {
            float antes = g->vx;
            g->vx += (in->axis > 0.0f ? 1.0f : -1.0f) *
                     lv->ground_accel * 1.92f *
                     sqrtf(fabsf(in->axis)) * dt;
            if ((antes > 0.0f && g->vx < 0.0f) ||
                (antes < 0.0f && g->vx > 0.0f))
                g->vx = 0.0f;
        } else if (lv->schema_version >= 73 &&
            ((in->axis > 0.0f && g->vx > lv->max_speed) ||
             (in->axis < 0.0f && g->vx < -lv->max_speed))) {
            /* v167: no ar o embalo nao decai (atrito aereo
             * original = 0; o decaimento de 55 comia ~25 px/s
             * medios e o vao da esteira da 34, desenhado p/
             * 955 px/s constantes, so cruzava com pulo tardio
             * de coyote). No chao segue decaindo. */
            float dec = (g->grounded ? 170.0f : 0.0f) * dt;
            if (g->vx > lv->max_speed + dec) g->vx -= dec;
            else if (g->vx < -lv->max_speed - dec) g->vx += dec;
            else g->vx = in->axis > 0.0f ? lv->max_speed
                                         : -lv->max_speed;
        } else {
            g->vx += in->axis * accel * dt;
            if (g->vx > lv->max_speed &&
                in->axis > 0.0f && lv->schema_version < 73)
                g->vx = lv->max_speed;
            else if (g->vx > lv->max_speed && in->axis > 0.0f &&
                     g->vx - in->axis * accel * dt <= lv->max_speed)
                g->vx = lv->max_speed;
            if (g->vx < -lv->max_speed &&
                in->axis < 0.0f && lv->schema_version < 73)
                g->vx = -lv->max_speed;
            else if (g->vx < -lv->max_speed && in->axis < 0.0f &&
                     g->vx - in->axis * accel * dt >= -lv->max_speed)
                g->vx = -lv->max_speed;
        }
    } else {
        /* v217: soltar em velocidade normal de corrida freia
         * rapido (ate 1,6x a aceleracao); acima do maximo o
         * embalo de esteira/speedUp/ladeira segue decaindo
         * suave (420, v81), p/ nao quebrar essas mecanicas. */
        float freio = lv->schema_version >= 73
                          ? (g->grounded
                                 ? (g->brake_release_t > 0.0f &&
                                            fabsf(g->vx) <=
                                                lv->max_speed
                                        ? lv->ground_accel * 1.6f
                                        : 420.0f)
                                 : 70.0f)
                          : (g->grounded ? 1600.0f : 120.0f);
        if (g->brake_release_t > 0.0f)
            g->brake_release_t -= dt;
        float dec = freio * dt;
        if (g->vx > dec) g->vx -= dec;
        else if (g->vx < -dec) g->vx += dec;
        else g->vx = 0.0f;
    }

    /* Pulo com buffer + coyote */
    if (g->jump_buffer_timer > 0.0f &&
        (g->grounded || g->coyote_timer > 0.0f)) {
        g->vy = -lv->jump_velocity * g->gravity_dir;
        /* v155: original alterna pl_jump1/2/3. */
        {
            static int jump_variant;
            g->audio_events |= jump_variant == 0 ? RB4_SFX_JUMP :
                               jump_variant == 1 ? RB4_SFX_JUMP2 :
                                                   RB4_SFX_JUMP3;
            jump_variant = (jump_variant + 1) % 3;
        }
        g->grounded = 0;
        g->stairs_hold = 0; /* v168: pular sai da escada */
        g->jumped_air = 1; /* v165: pulo sem expressao de susto */
        g->coyote_timer = 0.0f;
        g->jump_buffer_timer = 0.0f;
    }

    /* v241 (Lucas: empurrando pedra a bola nao gira,
     * parece png): o giro vem do deslocamento real do
     * quadro, nao do vx final -- encostado na pedra o
     * vx e amortecido a cada subpasso (x0,4) e o angulo
     * quase nao andava, mesmo a bola avancando junto
     * com a pedra. */
    { float px0 = g->px;
    update_crates(g, dt);
    update_bodies(g, dt);

    g->grounded = 0;
    for (sub = 0; sub < substeps; sub++) {
        /* v166 (Lucas): mundo da lua (4) gravidade metade:
         * pulo 2x mais alto, queda demora 2x (mesma
         * velocidade de pulo). So o jogador; corpos/chefes
         * mantem a fisica das mecanicas. */
        /* v168: segurando na escada sem cima/baixo, sem
         * gravidade (senao afundava ~30 px/s ate o fundo). */
        if (!g->stairs_hold)
            g->vy += lv->gravity * (lv->world == 4 ? 0.5f : 1.0f) *
                     g->gravity_dir * sdt;
        /* v102: arrasto em queda longa (fase 50 caia em 3 s
         * contra ~9 s do video; terminal 5525 sem arrasto).
         * So acima de 760 px/s, pulo intacto. */
        /* v191 (Lucas: queda lunar demorando 2x tambem na
         * queda longa): limiar do arrasto metade no mundo 4
         * (760 -> 380); com a gravidade metade, a terminal
         * lunar fica metade da normal. Pulo intacto. */
        if (lv->schema_version >= 73 &&
            g->vy * g->gravity_dir >
                (lv->world == 4 ? 380.0f : 760.0f)) {
            float excess = g->vy * g->gravity_dir -
                           (lv->world == 4 ? 380.0f : 760.0f);
            float k = 4.5f * sdt;
            if (k > 1.0f) k = 1.0f;
            g->vy -= excess * k * g->gravity_dir;
        }
        if (g->vy > lv->terminal_velocity) g->vy = lv->terminal_velocity;
        if (g->vy < -lv->terminal_velocity) g->vy = -lv->terminal_velocity;
        g->prev_px = g->px; g->prev_py = g->py;
        g->px += g->vx * sdt;
        g->py += g->vy * sdt;
        collide_player_terrain(g);
        collide_player_bodies(g);
        collide_player_crates(g);
        collide_specials(g);
        collide_moving_gates(g);
        collide_player_terrain(g);
        separate_boulder_side(g); /* v250 */
        /* Limites do mundo (v36): nao sai nem cai fora da fase
         * pelas bordas (fases 2/3 nao tem parede na esquerda). */
        if (g->px < lv->player_radius) {
            g->px = lv->player_radius;
            if (g->vx < 0.0f) g->vx = 0.0f;
        }
        if (g->px > lv->width - lv->player_radius) {
            g->px = lv->width - lv->player_radius;
            if (g->vx > 0.0f) g->vx = 0.0f;
        }
    }
    g->angle += (g->px - px0) / lv->player_radius;
    }

    /* Mola da ponte: afunda com o jogador sobre ela (mais no meio),
     * volta ao repouso ao sair. A superficie de colisao acompanha a
     * deflexao (effective_segment), entao a bola desce junto. */
    {
        float target = 0.0f;
        if (g->grounded && g->level.bridge_x1 > g->level.bridge_x0 &&
            g->px > g->level.bridge_x0 && g->px < g->level.bridge_x1) {
            float surf;
            if (rb4_terrain_surface_y(g, g->px, g->py, g->py + 80.0f,
                                      &surf) &&
                fabsf((g->py + lv->player_radius) - surf) < 26.0f) {
                float t = (g->px - g->level.bridge_x0) /
                          (g->level.bridge_x1 - g->level.bridge_x0);
                target = RB4_BRIDGE_MAX * sinf(t * (float)M_PI);
            }
        }
        g->bridge_vy += (90.0f * (target - g->bridge_y) -
                         10.0f * g->bridge_vy) * dt;
        g->bridge_y += g->bridge_vy * dt;
        if (g->bridge_y < -3.0f) g->bridge_y = -3.0f;
        if (g->bridge_y > RB4_BRIDGE_MAX + 3.0f)
            g->bridge_y = RB4_BRIDGE_MAX + 3.0f;
    }

    /* Estrelas */
    for (i = 0; i < lv->coin_count; i++) {
        Rb4Coin *c = &lv->coins[i];
        float dx, dy;
        if (c->taken) continue;
        dx = g->px - c->x;
        dy = g->py - c->y;
        if (dx * dx + dy * dy < 42.0f * 42.0f) {
            c->taken = 1;
            g->stars += c->value;
            grant_achievement(g, c->ach_id);
            g->audio_events |= RB4_SFX_STAR;
        }
    }

    /* Chaves douradas do resgate (chefe 75, fase final). */
    if (g->boss_keys_active) {
        for (i = 0; i < 3; i++) {
            float dx, dy;
            if (g->boss_key_taken[i] || i != g->boss_keys_have) continue;
            dx = g->px - g->boss_key_x[i];
            dy = g->py - g->boss_key_y[i];
            if (dx * dx + dy * dy < 52.0f * 52.0f) {
                g->boss_key_taken[i] = 1;
                g->boss_keys_have++;
                g->audio_events |= RB4_SFX_KEY;
            }
        }
    }
    update_specials(g, in, dt);
    update_entities(g, dt);
    if (g->state == RB4_STATE_JOGANDO) update_sensors(g, in, dt);
    separate_boulder_side(g); /* v250: posicao final fora da pedra */
    if (g->state != RB4_STATE_JOGANDO) {
        update_camera(g);
        return;
    }

    /* Bandeira / fim (inativa enquanto o chefe nao cai).
     * goal_kind 1 (winTeleport) termina SO pelo sensor kind 6
     * (poligono exato): o retangulo do goal e so referencia e
     * nao pode disparar por proximidade (fase 57: retangulo
     * inflado encostava na plataforma do spawn). */
    if ((!lv->boss.present || lv->boss.defeated) &&
        lv->goal_kind != 1 &&
        (lv->goal_kind != 2 || v71_goal_open(g))) {
        float cx = clampf(g->px, lv->goal_x, lv->goal_x + lv->goal_w);
        float cy = clampf(g->py, lv->goal_y, lv->goal_y + lv->goal_h);
        float dx = g->px - cx;
        float dy = g->py - cy;
        if (dx * dx + dy * dy < lv->player_radius * lv->player_radius)
            finish_level(g);
    }

    /* Queda: perde um coracao e renasce mantendo as estrelas;
     * sem coracoes, fim de jogo (volta ao seletor). */
    /* v116: fosso ignora invulnerabilidade de spawn (cair
     * logo apos renascer demorava ~0,5 s invisivel). */
    /* v165 (Lucas): caindo no abismo sem volta = cara
     * assustada, mas so morre a ~90% da profundidade
     * (antes morria a ~30% da queda). */
    g->abyss_face = 0;
    if (g->state == RB4_STATE_JOGANDO && g->death_t <= 0.0f &&
        !g->grounded && g->vy * g->gravity_dir > 400.0f) {
        /* v166 (Lucas): cara de medo so na queda no abismo
         * sem volta, nunca no pulo. Dentro do sensor de
         * precipicio abaixo do topo vale mesmo vindo de
         * pulo; fora dele, so queda que nao veio de pulo. */
        float surf;
        int no_precipicio = 0, si;
        /* v205: sensor de precipicio so conta na faixa dele
         * e no sentido da queda (o do teto da 59, y=-186,
         * contava p/ qualquer queda p/ baixo: py>=y sempre).
         * E onde TODOS os precipicios sao faixas de largura
         * total nas bordas (50: so y=5002; 59/57/58: teto+
         * fundo), o sensor define a fronteira do abismo:
         * queda interior longa e o jogo (shaft da 50, flip
         * de gravidade da 59), nao abismo -- sem o fallback
         * "sem terreno abaixo" nesses niveis. Entrando na
         * faixa, a cara aparece como antes. */
        int precip_total = 0, precip_faixa_total = 0;
        for (si = 0; si < lv->sensor_count; si++) {
            Rb4Sensor *sn = &lv->sensors[si];
            if (sn->kind != RB4_SENSOR_PRECIPICE) continue;
            precip_total++;
            if (sn->w >= lv->width) precip_faixa_total++;
            /* faixa do lado da queda: fundo p/ gravidade
             * normal, teto p/ invertida (sensores de teto
             * das 54/56/57/58/59 ficam na metade de cima) */
            if (g->px >= sn->x && g->px <= sn->x + sn->w &&
                (g->gravity_dir > 0.0f
                     ? (sn->y >= lv->height * 0.5f &&
                        g->py >= sn->y - lv->player_radius * 2.0f)
                     : (sn->y + sn->h <= lv->height * 0.5f &&
                        g->py <= sn->y + sn->h +
                                     lv->player_radius * 2.0f)))
                no_precipicio = 1;
        }
        if (no_precipicio ||
            (!g->jumped_air &&
             !(precip_total > 0 &&
               precip_faixa_total == precip_total) &&
             !rb4_terrain_surface_y(g, g->px, g->py,
                                    lv->height + 400.0f, &surf))) {
            g->abyss_face = 1;
            ensure_sprite(g, "rb4-morte-abismo-0", 120, 120);
        }
    }
    if (g->sad_t > 0.0f) g->sad_t -= dt; /* v166 */
    if (g->state == RB4_STATE_JOGANDO && g->death_t <= 0.0f &&
        (g->py > lv->height + 90.0f || g->py < -420.0f)) { /* v124 */
        /* v170: abismo fora do sensor igual ao do sensor --
         * animacao assustada de 0,9 s (antes respawn imediato
         * sem animacao nos mundos sem sensor). O helper ja
         * preserva o anti-coracao-duplo (hurt_blink_t < 1,40,
         * v108/v109/v143) e o som queda+anjo (v169). A queda
         * fora do mundo ignora a invulnerabilidade de spawn
         * (v116: cair logo apos renascer nao espera) e a de
         * pisada, como o caminho antigo ignorava: zera as
         * duas so p/ esta chamada (o respawn/game over no
         * fim da animacao as redefine). */
        g->spawn_invuln_t = 0.0f;
        if (g->hurt_blink_t <= 0.0f) g->invuln_t = 0.0f;
        instant_death_kind(g, RB4_DEATH_ABYSS, g->px, g->py);
    }

    collide_crates_cargo6(g, dt); /* v242: sem sobrepor no desenho */
    update_camera(g);
}

/* v78 (Lucas): ao confirmar, a opcao escolhida fica verde por
 * ~0,25 s (anel branco -> verde) antes da acao, como no original. */
static void confirm_flash(Rb4Game *g, int pending, int arg)
{
    g->confirm_flash_t = 0.25f;
    g->confirm_pending = pending;
    g->confirm_arg = arg;
    /* v103: verde fica no item confirmado, nao segue cursor. */
    g->confirm_state = g->state;
    g->confirm_cursor = g->state == RB4_STATE_CONFIG ? g->config_cursor
                      : g->state == RB4_STATE_PAUSA ? g->pause_cursor
                      : g->state == RB4_STATE_PERSONAGENS ? g->char_cursor
                      : g->state == RB4_STATE_SELETOR ? g->selector_cursor
                      : g->menu_sel;
}

void rb4_step(Rb4Game *g, const Rb4Input *in, float dt)
{
    if (g->confirm_flash_t > 0.0f) {
        g->confirm_flash_t -= dt;
        /* v102: flash sem acao pendente (Configuracoes/som da
         * pausa) nao trava o input por 0,25 s. */
        if (g->confirm_flash_t > 0.0f && g->confirm_pending) return;
        if (g->confirm_flash_t > 0.0f) goto flash_sem_pendencia;
        g->confirm_flash_t = 0.0f;
        if (g->confirm_pending) {
            int pending = g->confirm_pending;
            int arg = g->confirm_arg;
            g->confirm_pending = 0;
            if (pending == 1) { /* menu -> tela arg */
                g->state = (Rb4State)arg;
            } else if (pending == 2) { /* personagem -> menu */
                if (g->character != arg) {
                    /* v129: libera expressoes do personagem
                     * anterior (ciclar os 8 retinha ~8 MiB ate
                     * a proxima carga); compacta acima da base. */
                    if (g->base_sprite_count > 0) {
                        int keep2 = g->base_sprite_count, si2;
                        for (si2 = g->base_sprite_count;
                             si2 < g->sprite_count; si2++) {
                            if (strncmp(g->sprites[si2].name,
                                        "rb4-splash-", 11) == 0) {
                                if (keep2 != si2)
                                    g->sprites[keep2] =
                                        g->sprites[si2];
                                keep2++;
                            } else {
                                level_free(g->sprites[si2].px);
                                level_free(g->sprites[si2].scaled);
                            }
                        }
                        for (si2 = keep2; si2 < g->sprite_count;
                             si2++)
                            memset(&g->sprites[si2], 0,
                                   sizeof(g->sprites[si2]));
                        g->sprite_count = keep2;
                    }
                    /* v132: a compactacao acima liberou TODA a
                     * arte acima da base, inclusive a da fase
                     * residente e a tela do seletor, cujos
                     * indices numericos as entidades guardam.
                     * Sem invalidar, reentrar na MESMA fase nao
                     * recarregava (loaded_level == level) e
                     * inimigos/caixas desenhavam expressoes da
                     * bola. Marca nao-residente: a proxima
                     * entrada recarrega e reconstroi indices. */
                    g->loaded_level = -1;
                    g->caches_next = g->level.placement_count;
                    /* v138: a tela do seletor e slot da base
                     * (abaixo de base_sprite_count) e NAO foi
                     * liberada pela compactacao; invalidar os
                     * marcadores forcava reler 3,5 MiB do
                     * pendrive no render ao reentrar no seletor
                     * com a tela ja residente. Mundo/idioma
                     * diferentes continuam recarregando. */
                    g->character = arg;
                    g->save_dirty = 1;
                    g->settings_version++;
                    /* v125: IO das expressoes aqui, no menu,
                     * nao na transicao de fase. */
                    rb4_preload_character_expressions(g);
                }
                g->state = RB4_STATE_MENU;
            } else if (pending == 3) { /* seletor -> fase arg */
                int cena;
                if (rb4_load_level(g, arg) != 0) {
                    g->selector_notice = 2;
                    g->selector_notice_t = 2.0f;
                    return;
                }
                cena = cena_intro_da_fase(arg);
                g->current_level = arg;
                g->selector_notice = 0;
                if (cena >= 0 && !(g->scenes_seen & (1 << cena))) {
                    /* v103: vista so ao terminar a cena. */
                    cena_iniciar(g, cena, arg, 0);
                } else rb4_start_level(g);
            } else if (pending == 4) { /* pausa, cursor arg */
                /* v230 (Lucas): som toca no clique, nao aqui:
                 * continuar=un_pause, reiniciar/fases=btn_click1. */
                if (arg == 0) { g->state = RB4_STATE_JOGANDO; }
                else if (arg == 1) { start_level_ex(g, 1); g->level_title_t = 0.0f; /* v105 */ }
                else if (arg == 2) { selector_sync_to_level(g, g->current_level); g->state = RB4_STATE_SELETOR; }
            } else if (pending == 5) { /* pausa: mutar apos o clique */
                /* v230 (Lucas): btn_click1 ao mutar; desliga so
                 * depois do flash p/ o clique ser ouvido.
                 * v231 (Lucas): mutar para a musica E os sons. */
                g->sound_on = 0;
                g->music_on = 0;
                g->save_dirty = 1;
                g->settings_version++;
            }
            return;
        }
    }
flash_sem_pendencia:
    /* v107/v109: clique ao navegar, so nas direcoes que
     * movem algo naquela tela (sem clique fantasma).
     * v111: direcoes opostas no mesmo frame se cancelam e
     * nao clicam (esquerda+direita clicava sem mover nada
     * em todas as telas; LB+RB idem no seletor). */
    { int lr = in->left_pressed != in->right_pressed;
      int ud = in->up_pressed != in->down_pressed;
      int mundo = in->prev_world_pressed !=
                  in->next_world_pressed;
      /* v117: CONFIG esquerda/direita so clica se o valor
       * muda (ramo changed); LB+direita/RB+esquerda no
       * seletor cancelam e nao clicam. */
      int cancela = (in->prev_world_pressed &&
                     in->right_pressed &&
                     !in->next_world_pressed) ||
                    (in->next_world_pressed &&
                     in->left_pressed &&
                     !in->prev_world_pressed) ||
                    /* v118: LB+RB+esq/dir cancelam sem clique. */
                    (in->prev_world_pressed &&
                     in->next_world_pressed &&
                     (in->left_pressed || in->right_pressed));
      if (g->sound_on &&
          ((g->state == RB4_STATE_MENU && lr) ||
           (g->state == RB4_STATE_PERSONAGENS && (lr || ud)) ||
           (g->state == RB4_STATE_SELETOR &&
            (ud || ((lr || mundo) && !cancela))) ||
           (g->state == RB4_STATE_CONFIG && ud) ||
           (g->state == RB4_STATE_PAUSA && lr)))
          g->audio_events |= RB4_SFX_CLICK;
    }
    switch (g->state) {
    case RB4_STATE_MENU:
        /* v169: abertura so no boot. Qualquer entrada pula
         * p/ o menu final E ja vale como entrada normal
         * (nao come o toque); sem entrada, o relogio anda e
         * as camadas sao liberadas ao fim. */
        if (g->menu_intro_active) {
            if (in->left_pressed || in->right_pressed ||
                in->up_pressed || in->down_pressed ||
                in->confirm_pressed || in->back_pressed ||
                in->pause_pressed || in->jump_pressed ||
                in->restart_pressed || in->prev_world_pressed ||
                in->next_world_pressed ||
                in->axis > 0.5f || in->axis < -0.5f) {
                abertura_liberar(g);
                g->menu_intro_t = RB4_ABERTURA_TOTAL_S;
            } else {
                g->menu_intro_t += dt;
                if (g->menu_intro_t >= RB4_ABERTURA_TOTAL_S) {
                    abertura_liberar(g);
                    g->menu_intro_t = RB4_ABERTURA_TOTAL_S;
                }
                break;
            }
        }
        if (in->left_pressed)  g->menu_sel = (g->menu_sel + 2) % 3;
        if (in->right_pressed) g->menu_sel = (g->menu_sel + 1) % 3;
        if (in->confirm_pressed && !in->left_pressed && !in->right_pressed) { g->audio_events |= RB4_SFX_CLICK;
            confirm_flash(g, 1, g->menu_sel == 0
                          ? RB4_STATE_PERSONAGENS
                          : g->menu_sel == 2 ? RB4_STATE_CONFIG
                                             : RB4_STATE_SELETOR);
        }
        break;
    case RB4_STATE_PERSONAGENS: {
        int col = g->char_cursor % 4;
        int row = g->char_cursor / 4;
        if (in->left_pressed)  col = (col + 3) % 4;
        if (in->right_pressed) col = (col + 1) % 4;
        if (in->up_pressed != in->down_pressed) row = 1 - row; /* v107 */
        g->char_cursor = row * 4 + col;
        /* v105: voltar tem prioridade sobre confirmar. */
        if (in->back_pressed) {
            g->audio_events |= RB4_SFX_CLICK;
            g->char_cursor = g->character; /* cancela a navegacao */
            g->state = RB4_STATE_MENU;
        } else if (in->confirm_pressed && !in->left_pressed && !in->right_pressed && !in->up_pressed && !in->down_pressed) {
            g->audio_events |= RB4_SFX_CLICK;
            confirm_flash(g, 2, g->char_cursor);
        }
        break;
    }
    case RB4_STATE_CONFIG: {
        int dir = 0;
        /* v115: cima/baixo+acao no mesmo frame agia na linha
         * nova (down+A desligava o som; up+A ligava o controle
         * alternativo). Mesmo padrao da v114: acao so sem
         * direcao no frame. */
        int moveu = in->up_pressed || in->down_pressed;
        /* v118: direcao+B volta sem mover o cursor. */
        if (in->up_pressed && !in->down_pressed && !in->back_pressed)
            g->config_cursor = (g->config_cursor + 3) % 4;
        if (in->down_pressed && !in->up_pressed && !in->back_pressed)
            g->config_cursor = (g->config_cursor + 1) % 4;
        if (in->left_pressed) dir = -1;
        if (in->right_pressed) dir = dir ? 0 : 1; /* v105: cancelam */
        if (moveu) dir = 0;
        /* v105: A so cicla sem direcao no mesmo frame. */
        if (in->confirm_pressed && !in->back_pressed && dir == 0 &&
            !moveu &&
            !in->left_pressed && !in->right_pressed) { dir = 1; confirm_flash(g, 0, 0); }
        if (in->back_pressed) dir = 0; /* v104: voltar tem prioridade */
        if (dir != 0) {
            /* v113: esquerda/direita definem o valor (esq=desliga/
             * padrao, dir=liga/alternativo); A continua alternando.
             * Antes esquerda 2x religava o que a 1a desligou. */
            int via_a = in->confirm_pressed && !in->left_pressed &&
                        !in->right_pressed;
            int changed = 1;
            switch (g->config_cursor) {
            case 0: { int v = via_a ? !g->music_on : dir > 0;
                      changed = v != g->music_on; g->music_on = v; } break;
            case 1: { int v = via_a ? !g->sound_on : dir > 0;
                      changed = v != g->sound_on; g->sound_on = v; } break;
            case 2: { int v = via_a ? !g->controls_alt : dir > 0;
                      changed = v != g->controls_alt;
                      g->controls_alt = v; } break;
            default: /* idioma: esquerda/direita/A cicla PT->ES->EN */
                g->language = (g->language + dir + RB4_LANG_COUNT) %
                              RB4_LANG_COUNT;
                break;
            }
            if (changed) {
                confirm_flash(g, 0, 0); /* v106 verde tambem L/R */
                /* v102: clique ao mudar valor (suprimido ao
                 * desligar o som, pois sound_on ja caiu). */
                if (g->sound_on) g->audio_events |= RB4_SFX_CLICK;
                g->save_dirty = 1;
                g->settings_version++;
            }
        } else if (in->back_pressed) {
            g->audio_events |= RB4_SFX_CLICK;
            g->state = RB4_STATE_MENU;
        }
        break;
    }
    case RB4_STATE_SELETOR: {
        int col = g->selector_cursor % 5;
        int row = g->selector_cursor / 5;
        if (g->selector_notice_t > 0.0f) {
            g->selector_notice_t -= dt;
            if (g->selector_notice_t <= 0.0f) g->selector_notice = 0;
        }
        if (in->prev_world_pressed || in->next_world_pressed ||
            in->left_pressed || in->right_pressed ||
            in->up_pressed || in->down_pressed)
            { g->selector_notice = 0; g->selector_notice_t = 0.0f; }
            /* v103 aviso nao persiste; v129: timer junto, senao
             * menus estaticos re-renderizavam p/ sempre */
        /* v105: uma troca de mundo por frame (LB+esquerda na
         * borda trocava duas vezes). */
        int trocou_mundo = 0;
        /* v111: LB+RB juntos cancelam (antes trocava um
         * mundo para tras). */
        if (in->prev_world_pressed && !in->next_world_pressed &&
            !in->right_pressed && !in->back_pressed) { /* v118 */
            g->selector_world = (g->selector_world + RB4_WORLD_COUNT - 1) %
                                RB4_WORLD_COUNT;
            trocou_mundo = 1;
        }
        if (in->next_world_pressed && !in->prev_world_pressed &&
            !in->left_pressed && !trocou_mundo &&
            !in->back_pressed) { /* v118 */
            g->selector_world = (g->selector_world + 1) % RB4_WORLD_COUNT;
            trocou_mundo = 1;
        }
        /* v115: LB+direita / RB+esquerda cancelam (antes a
         * combinacao oposta trocava de mundo e caia na coluna
         * contraria). */
        if (in->left_pressed && !in->right_pressed &&
            !in->next_world_pressed && !trocou_mundo &&
            !in->back_pressed) { /* v118 */
            if (col > 0) col--;
            else if (trocou_mundo) col = 4;
            else { /* borda esquerda: mundo anterior, ultima coluna */
                g->selector_world = (g->selector_world +
                                     RB4_WORLD_COUNT - 1) % RB4_WORLD_COUNT;
                col = 4; trocou_mundo = 1; /* v142: borda nao acumula c/ cima/baixo */
            }
        }
        if (in->right_pressed && !in->left_pressed &&
            !in->prev_world_pressed && !trocou_mundo &&
            !in->back_pressed) { /* v118 */
            if (col < 4) col++;
            else if (trocou_mundo) col = 0;
            else { /* borda direita: proximo mundo, primeira coluna */
                g->selector_world = (g->selector_world + 1) %
                                    RB4_WORLD_COUNT;
                col = 0; trocou_mundo = 1; /* v142 */
            }
        }
        /* v116: LB/RB + direcao no mesmo frame nao acumula. */
        if (in->up_pressed && !trocou_mundo && !in->back_pressed)
            row = (row + 2) % 3; /* v118 */
        if (in->down_pressed && !trocou_mundo && !in->back_pressed)
            row = (row + 1) % 3;
        g->selector_cursor = row * 5 + col;
        /* v105: voltar tem prioridade sobre confirmar. */
        if (in->back_pressed) {
            g->audio_events |= RB4_SFX_CLICK;
            g->selector_notice = 0; g->selector_notice_t = 0.0f;
            g->state = RB4_STATE_MENU;
        } else if (in->confirm_pressed && !in->left_pressed && !in->right_pressed && !in->up_pressed && !in->down_pressed && !in->prev_world_pressed && !in->next_world_pressed) {
            int level = g->selector_world * RB4_LEVELS_PER_WORLD +
                        g->selector_cursor + 1;
            if (rb4_level_unlocked(g, level) &&
                rb4_level_implemented(level))
                g->audio_events |= RB4_SFX_CLICK; /* v104 */
            if (!rb4_level_unlocked(g, level)) {
                g->selector_notice = 1; /* bloqueada */
                g->selector_notice_t = 2.0f;
            } else if (!rb4_level_implemented(level)) {
                g->selector_notice = 2; /* em breve */
                g->selector_notice_t = 2.0f;
            } else {
                confirm_flash(g, 3, level); /* verde, depois carrega */
            }
        }
        break;
    }
    case RB4_STATE_JOGANDO:
        /* v102: Start durante o wipe-in revelava a fase toda
         * atras da pausa; espera o wipe terminar. */
        if (in->pause_pressed && g->transition_reveal_t <= 0.0f) { g->audio_events |= RB4_SFX_PAUSE; g->pause_cursor = 0; g->confirm_flash_t = 0.0f; g->state = RB4_STATE_PAUSA; break; }
        /* v105: RB tambem espera o wipe-in (como o Start). */
        if (in->restart_pressed && g->transition_reveal_t <= 0.0f) { g->audio_events |= RB4_SFX_RESET; start_level_ex(g, 1); g->level_title_t = 0.0f; break; } /* v100 restart sem titulo */
        if (g->transition_reveal_t > 0.0f) {
            g->transition_reveal_t -= dt;
            if (g->transition_reveal_t < 0.0f)
                g->transition_reveal_t = 0.0f;
        }
        if (g->level_title_t > 0.0f) {
            g->level_title_t -= dt;
            if (g->level_title_t < 0.0f) g->level_title_t = 0.0f;
        }
        step_gameplay(g, in, dt);
        break;
    case RB4_STATE_PAUSA:
        /* Menu de pausa original: continuar / reiniciar / fases /
         * som (botoes vermelhos do Level.plist). Start ou B volta
         * direto; RB reinicia, como antes. */
        if (in->left_pressed)
            g->pause_cursor = (g->pause_cursor + 3) % 4;
        if (in->right_pressed)
            g->pause_cursor = (g->pause_cursor + 1) % 4;
        if (in->pause_pressed || in->back_pressed) {
            g->audio_events |= RB4_SFX_UNPAUSE; /* v99 un_pause */
            g->state = RB4_STATE_JOGANDO;
        }
        else if (in->restart_pressed) {
            /* v230 (Lucas): reiniciar na pausa = btn_click1. */
            g->audio_events |= RB4_SFX_CLICK;
            start_level_ex(g, 1); g->level_title_t = 0.0f;
        }
        else if (in->confirm_pressed && !in->left_pressed && !in->right_pressed) {
            /* v230 (Lucas): continuar=un_pause; reiniciar,
             * fases e mutar=btn_click1. Um som so, no clique. */
            if (g->pause_cursor == 0) {
                g->audio_events |= RB4_SFX_UNPAUSE;
                confirm_flash(g, 4, 0);
            } else if (g->pause_cursor < 3) {
                g->audio_events |= RB4_SFX_CLICK;
                confirm_flash(g, 4, g->pause_cursor);
            } else if (g->sound_on || g->music_on) {
                /* v231 (Lucas): mutar para musica e sons. */
                g->audio_events |= RB4_SFX_CLICK;
                confirm_flash(g, 5, 0); /* muta apos o flash */
            } else {
                g->sound_on = 1; /* desmuta ja p/ ouvir o clique */
                g->music_on = 1;
                g->save_dirty = 1;
                g->settings_version++;
                g->audio_events |= RB4_SFX_CLICK;
                confirm_flash(g, 0, 0);
            }
        }
        break;
    case RB4_STATE_FIM: {
        /* v78 (video do Lucas): sem menu. Wipe preto da esquerda
         * para a direita, preto enquanto a proxima fase carrega e
         * wipe-in da esquerda ja jogando, com "NIVEL NN" no topo.
         * v79: 0,5 s mais lenta no total (wipe-out 0,7 s, preto
         * minimo +0,1 s, wipe-in 0,7 s), a pedido do Lucas. */
        int next;
        if (g->transition_stage == 0) {
            g->flag_anim += dt;
            if (g->flag_anim >= RB4_TRANSITION_WIPE_OUT_S) {
                g->flag_anim = RB4_TRANSITION_WIPE_OUT_S;
                g->transition_stage = 1;
                g->transition_black_t = RB4_TRANSITION_BLACK_S;
            }
            break;
        }
        if (g->transition_black_t > 0.0f) {
            /* Preto total apresentado por pelo menos 0,1 s antes
             * da carga (que segue sob o preto, como na v77/v78). */
            g->transition_black_t -= dt;
            if (g->transition_black_t > 0.0f) break;
            g->transition_black_t = 0.0f;
        }
        next = g->current_level + 1;
#if RB4_FIM_VOLTA_SELETOR
        /* v155 diagnostico (Lucas): fim de fase volta ao
         * seletor, sem carregar a proxima (jeito da v40). */
        selector_sync_to_level(g, next > RB4_LEVEL_COUNT
                                      ? RB4_LEVEL_COUNT : next);
        g->state = RB4_STATE_SELETOR;
        break;
#endif
        if (next > RB4_LEVEL_COUNT) {
            selector_sync_to_level(g, RB4_LEVEL_COUNT);
            g->state = RB4_STATE_SELETOR;
        } else if (rb4_load_level(g, next) != 0) {
            selector_sync_to_level(g, next);
            g->selector_notice = 2; /* v127: avisa, como no seletor */
            g->selector_notice_t = 2.0f;
            g->state = RB4_STATE_SELETOR;
        } else {
            int cena = cena_intro_da_fase(next);
            g->current_level = next;
            if (cena >= 0 && !(g->scenes_seen & (1 << cena))) {
                cena_iniciar(g, cena, next, 0);
            } else {
                rb4_start_level(g);
                g->transition_reveal_t = RB4_TRANSITION_WIPE_IN_S;
                if (!g->level.boss.present) g->level_title_t = 2.2f;
            }
        }
        break;
    }
    case RB4_STATE_CENA:
        cena_step(g, in, dt);
        break;
    case RB4_STATE_GAMEOVER:
        /* v166 (Lucas): morreu sem vidas, volta do inicio
         * da fase, nao para o seletor (automatica e seletor).
         * Checkpoint limpo, igual ao restart RB/pausa. */
        if (in->confirm_pressed || in->back_pressed) {
            g->audio_events |= RB4_SFX_RESET;
            start_level_ex(g, 1);
            g->level_title_t = 0.0f;
        }
        break;
    }
}

void rb4_update(Rb4Game *g, const Rb4Input *in, float frame_dt)
{
    Rb4Input step_in = *in;
    int steps = 0;
    if (!(frame_dt >= 0.0f)) frame_dt = 0.0f; /* v109 NaN */
    if (frame_dt > 0.25f) frame_dt = 0.25f;
    g->accumulator += frame_dt;
    while (g->accumulator >= RB4_FIXED_DT &&
           steps < RB4_MAX_STEPS_PER_FRAME) {
        int prev_level = g->loaded_level;
        Rb4State prev_state = g->state;
        rb4_step(g, &step_in, RB4_FIXED_DT);
        /* v124: se o passo carregou fase nova (1->2, seletor) ou
         * trocou de estado, descarta o resto do quadro: sem isto,
         * com fps baixo/hitch de IO, a bola andava na fase nova
         * antes do primeiro frame e o wipe-in nascia consumido. */
        if (g->loaded_level != prev_level || g->state != prev_state) {
            g->accumulator = 0.0f;
            break;
        }
        /* Bordas de botao valem so para o primeiro passo do quadro. */
        step_in.jump_pressed = 0;
        step_in.left_pressed = 0;
        step_in.right_pressed = 0;
        step_in.up_pressed = 0;
        step_in.down_pressed = 0;
        step_in.confirm_pressed = 0;
        step_in.back_pressed = 0;
        step_in.pause_pressed = 0;
        step_in.restart_pressed = 0;
        step_in.prev_world_pressed = 0;
        step_in.next_world_pressed = 0;
        g->accumulator -= RB4_FIXED_DT;
        steps++;
    }
    if (steps == RB4_MAX_STEPS_PER_FRAME && g->accumulator >= RB4_FIXED_DT)
        g->accumulator = 0.0f; /* descarta o excesso: sem espiral da morte */
    /* v169: cena decodifica so o quadro final deste update
     * (teto de 1 decode/quadro de video), nunca os
     * intermediarios dos passos fixos. */
    cena_resolver_pendente(g);
}

void rb4_frame(Rb4Game *g, const Rb4Input *in, float frame_dt)
{
    rb4_update(g, in, frame_dt);
    rb4_render(g);
}

/* ------------------------------------------------------------------ */
/* Renderizacao (framebuffer ARGB, clipping, caminho opaco rapido)     */
/* ------------------------------------------------------------------ */

/* Coordenadas logicas (1280x720) -> framebuffer 1280x720 (escala 1). */
static int fb_floor2(int v)
{
    return (int)floorf((float)v * RB4_FB_SCALE);
}
static int fb_ceil2(int v)
{
    return (int)ceilf((float)v * RB4_FB_SCALE);
}

/* v150 (Lucas): zoom +30% sem passe extra (era +22% na
 * v149). O gameplay e desenhado ja deslocado (camera
 * +148/+83) no canto superior esquerdo do framebuffer,
 * clipado ao recorte visivel 985x554, e expandido
 * in-place para 1280x720 (ver apply_camera_zoom). Fora do
 * gameplay o clip e a tela inteira. */
#define RB4_ZOOM_CROP_W 985
#define RB4_ZOOM_CROP_H 554
#define RB4_ZOOM_OFF_X 148
#define RB4_ZOOM_OFF_Y 83
/* v165 (Lucas no console): fase 1 fica com zoom +30% como
 * aprovado; fases 2-75 estavam desproporcionais a +30% e
 * passam a +20% (recorte 1067x600, offset 107/60). Os
 * valores correntes sao fixados em render_gameplay a partir
 * da fase; HUD/menus fora do zoom, como antes. */
static int rb4_zoom_crop_w = RB4_ZOOM_CROP_W;
static int rb4_zoom_crop_h = RB4_ZOOM_CROP_H;
static int rb4_zoom_off_x = RB4_ZOOM_OFF_X;
static int rb4_zoom_off_y = RB4_ZOOM_OFF_Y;
static int rb4_zoom_shift;
static int rb4_view_clip_x1 = RB4_FB_W;
static int rb4_view_clip_y1 = RB4_FB_H;

static void fill_rect(Rb4Game *g, int x, int y, int w, int h, uint32_t color)
{
    int x0 = fb_floor2(x), y0 = fb_floor2(y);
    int x1 = fb_ceil2(x + w), y1 = fb_ceil2(y + h);
    int xx, yy;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > rb4_view_clip_x1) x1 = rb4_view_clip_x1;
    if (y1 > rb4_view_clip_y1) y1 = rb4_view_clip_y1;
    for (yy = y0; yy < y1; yy++) {
        uint32_t *row = g->fb + yy * RB4_FB_W;
        for (xx = x0; xx < x1; xx++) row[xx] = color;
    }
}

static void blend_rect(Rb4Game *g, int x, int y, int w, int h,
                       uint32_t color, int alpha)
{
    int x0 = fb_floor2(x), y0 = fb_floor2(y);
    int x1 = fb_ceil2(x + w), y1 = fb_ceil2(y + h);
    int xx, yy;
    uint32_t src = ((uint32_t)alpha << 24) | (color & 0x00FFFFFFu);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > rb4_view_clip_x1) x1 = rb4_view_clip_x1;
    if (y1 > rb4_view_clip_y1) y1 = rb4_view_clip_y1;
    {
        /* v74: alfa constante (mascara da caverna em tela cheia):
         * premultiplicado uma vez, loop inteiro sem chamada. */
        unsigned int a = (unsigned int)alpha;
        unsigned int ia = 255u - a;
        unsigned int sr = div255(((src >> 16) & 255u) * a);
        unsigned int sg = div255(((src >> 8) & 255u) * a);
        unsigned int sb = div255((src & 255u) * a);
        /* v105: LUT do destino (pixel-identico, sem div255/px).
         * v130: cache por alfa -- o wipe chama 140x/quadro com
         * alfas variados e reconstruia a LUT toda vez. */
        static unsigned char lut_cache[256][256];
        static unsigned char lut_ok[256];
        const unsigned char *lut = lut_cache[ia];
        if (!lut_ok[ia]) {
            int li;
            for (li = 0; li < 256; li++)
                lut_cache[ia][li] =
                    (unsigned char)div255((unsigned int)li * ia);
            lut_ok[ia] = 1;
        }
        for (yy = y0; yy < y1; yy++) {
            uint32_t *row = g->fb + yy * RB4_FB_W;
            for (xx = x0; xx < x1; xx++) {
                uint32_t d = row[xx];
                row[xx] = 0xFF000000u |
                    ((sr + lut[(d >> 16) & 255u]) << 16) |
                    ((sg + lut[(d >> 8) & 255u]) << 8) |
                    (sb + lut[d & 255u]);
            }
        }
    }
}

/* Blit com escala (nearest) e clipping num destino qualquer.
 * Coordenadas ja em pixels do destino. */
/* v96: clip inferior opcional (ourico m2 meio enterrado). Em
 * coordenadas do destino; RB4_FB_H = sem clip. */
static int rb4_clip_y1 = 100000;
static void blit_flip_to(uint32_t *dst, int dst_w, int dst_h,
                         const Rb4Sprite *sp, float dx, float dy,
                         float dw, float dh, int flip)
{
    int x0, y0, x1, y1, x, y;
    if (!sp || !sp->px || dw <= 0.0f || dh <= 0.0f) return;
    x0 = (int)floorf(dx);
    y0 = (int)floorf(dy);
    x1 = (int)ceilf(dx + dw);
    y1 = (int)ceilf(dy + dh);
    if (x1 <= 0 || y1 <= 0 || x0 >= dst_w || y0 >= dst_h) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > dst_w) x1 = dst_w;
    if (y1 > dst_h) y1 = dst_h;
    if (dst_w == RB4_FB_W && x1 > rb4_view_clip_x1)
        x1 = rb4_view_clip_x1;
    if (dst_h == RB4_FB_H && y1 > rb4_view_clip_y1)
        y1 = rb4_view_clip_y1;
    if (dst_h == RB4_FB_H && y1 > rb4_clip_y1) y1 = rb4_clip_y1;

    /* Caminho rapido 1:1 opaco: copia por linha. v151
     * (higiene, nao e a causa do hang): dw/dh exatos, nao
     * (int)dw -- dw fracionario tipo sp->w+0,9 passava no
     * teste e o memcpy lia 1 px alem da linha (4 bytes OOB
     * na ultima linha). Fracionario cai no caminho generico
     * com clamp, pixel igual ao mapeamento correto. */
    if (!flip && sp->opaque && dw == (float)sp->w &&
        dh == (float)sp->h &&
        dx == (float)(int)dx && dy == (float)(int)dy) {
        int sx = x0 - (int)dx;
        int sy = y0 - (int)dy;
        int w = x1 - x0;
        for (y = y0; y < y1; y++, sy++)
            memcpy(dst + y * dst_w + x0, sp->px + sy * sp->w + sx,
                   (size_t)w * sizeof(uint32_t));
        return;
    }

    /* Mapa coluna destino -> coluna fonte, em faixas de ate 2048
     * colunas (v71: cache de terreno largo passava de 2048 e o
     * blit retornava sem desenhar, deixando a fase sem terreno). */
    {
        int xmap[2048];
        int chunk;
        for (chunk = x0; chunk < x1; chunk += 2048) {
            int cx1 = chunk + 2048 < x1 ? chunk + 2048 : x1;
            for (x = chunk; x < cx1; x++) {
                int sx = (int)(((float)x - dx) * (float)sp->w / dw);
                if (sx < 0) sx = 0;
                if (sx >= sp->w) sx = sp->w - 1;
                xmap[x - chunk] = flip ? sp->w - 1 - sx : sx;
            }
            for (y = y0; y < y1; y++) {
                int sy = (int)(((float)y - dy) * (float)sp->h / dh);
                const uint32_t *srow;
                uint32_t *drow;
                if (sy < 0) sy = 0;
                if (sy >= sp->h) sy = sp->h - 1;
                srow = sp->px + sy * sp->w;
                drow = dst + y * dst_w;
                if (sp->opaque) {
                    for (x = chunk; x < cx1; x++)
                        drow[x] = srow[xmap[x - chunk]];
                } else {
                    for (x = chunk; x < cx1; x++) {
                        /* v252: blend empacotado no alfa
                         * parcial (pixel-identico, v164). */
                        uint32_t spx = srow[xmap[x - chunk]];
                        unsigned int sa = spx >> 24;
                        drow[x] = sa == 0 ? drow[x]
                                  : sa == 255 ? spx
                                  : blend_px2(drow[x], spx);
                    }
                }
            }
        }
    }
}

static void blit_to(uint32_t *dst, int dst_w, int dst_h,
                    const Rb4Sprite *sp, float dx, float dy,
                    float dw, float dh)
{
    blit_flip_to(dst, dst_w, dst_h, sp, dx, dy, dw, dh, 0);
}

/* Amostra bilinear com alfa reto: interpola premultiplicado e
 * despremultiplica, sem franja preta nas bordas transparentes. */
static uint32_t sample_bilinear(const Rb4Sprite *sp, float u, float v)
{
    int x0, y0, x1, y1;
    float fx, fy;
    float a = 0.0f, r = 0.0f, gg = 0.0f, b = 0.0f;
    int i, j;
    if (u < 0.0f || v < 0.0f || u > (float)sp->w || v > (float)sp->h)
        return 0;
    u -= 0.5f; v -= 0.5f;
    x0 = (int)floorf(u); y0 = (int)floorf(v);
    fx = u - (float)x0; fy = v - (float)y0;
    x1 = x0 + 1; y1 = y0 + 1;
    for (j = 0; j < 2; j++) {
        for (i = 0; i < 2; i++) {
            int sx = i ? x1 : x0;
            int sy = j ? y1 : y0;
            float w = (i ? fx : 1.0f - fx) * (j ? fy : 1.0f - fy);
            uint32_t px;
            float pa;
            if (w <= 0.0f) continue;
            if (sx < 0) sx = 0;
            if (sy < 0) sy = 0;
            if (sx >= sp->w) sx = sp->w - 1;
            if (sy >= sp->h) sy = sp->h - 1;
            px = sp->px[sy * sp->w + sx];
            pa = (float)(px >> 24) / 255.0f;
            a += pa * w;
            r += (float)((px >> 16) & 255u) * pa * w;
            gg += (float)((px >> 8) & 255u) * pa * w;
            b += (float)(px & 255u) * pa * w;
        }
    }
    if (a <= 0.001f) return 0;
    {
        unsigned int ia = (unsigned int)(a * 255.0f + 0.5f);
        unsigned int ir = (unsigned int)(r / a + 0.5f);
        unsigned int ig = (unsigned int)(gg / a + 0.5f);
        unsigned int ib = (unsigned int)(b / a + 0.5f);
        if (ia > 255u) ia = 255u;
        if (ir > 255u) ir = 255u;
        if (ig > 255u) ig = 255u;
        if (ib > 255u) ib = 255u;
        return (ia << 24) | (ir << 16) | (ig << 8) | ib;
    }
}

/* Blit rotacionado (graus, sentido horario), bilinear, com flip X
 * opcional. Blend so contra o destino (framebuffer). */
static void blit_rot_flip_to(uint32_t *dst, int dst_w, int dst_h,
                             const Rb4Sprite *sp, float cx, float cy,
                             float dw, float dh, float deg, int flip)
{
    float rad, cs, sn, hw, hh, ext_x, ext_y;
    float inv_dw, inv_dh, step_lx, step_ly;
    int x0, y0, x1, y1, x, y, ox0;
    if (!sp || !sp->px || dw <= 0.0f || dh <= 0.0f) return;
    /* v110: bbox de conteudo (alfa>0) preguicoso, 1x por
     * sprite: o canvas 450 do chefe 75 girando varria a
     * bbox ~636 incluindo cantos transparentes (~9,7ms
     * host). Pular pixel cujos 4 taps tem alfa 0 nao muda
     * nenhum pixel (aa=0 ja era continue); amostragem e
     * acumulacao de u/v intactas = checksum identico. */
    if (!sp->content_valid) {
        Rb4Sprite *m = (Rb4Sprite *)sp;
        int xx, yy;
        m->content_x0 = sp->w; m->content_y0 = sp->h;
        m->content_x1 = -1; m->content_y1 = -1;
        for (yy = 0; yy < sp->h; yy++)
            for (xx = 0; xx < sp->w; xx++)
                if (sp->px[(size_t)yy * sp->w + xx] >> 24) {
                    if (xx < m->content_x0) m->content_x0 = xx;
                    if (xx > m->content_x1) m->content_x1 = xx;
                    if (yy < m->content_y0) m->content_y0 = yy;
                    if (yy > m->content_y1) m->content_y1 = yy;
                }
        if (m->content_x1 < 0) { /* tudo transparente */
            m->content_x0 = m->content_y0 = 0;
            m->content_x1 = m->content_y1 = -1;
        }
        m->content_valid = 1;
    }
    if (sp->content_x1 < 0) return;
    rad = deg * (float)M_PI / 180.0f;
    cs = cosf(rad);
    sn = sinf(rad);
    hw = dw * 0.5f;
    hh = dh * 0.5f;
    ext_x = fabsf(hw * cs) + fabsf(hh * sn);
    ext_y = fabsf(hw * sn) + fabsf(hh * cs);
    x0 = (int)floorf(cx - ext_x);
    x1 = (int)ceilf(cx + ext_x);
    y0 = (int)floorf(cy - ext_y);
    y1 = (int)ceilf(cy + ext_y);
    ox0 = x0 < 0 ? 0 : x0; /* v138: origem da acumulacao u/v */
    /* v138: aperta a bbox de destino ao conteudo (alfa>0)
     * transformado pela rotacao/flip, com a mesma margem de
     * 3 px do descarte por pixel + 2 de seguranca. O canvas
     * 450 do chefe 75 tem conteudo 231x228: girando, o loop
     * varria ~636x636 iteracoes, 3/4 descartadas. Pixel
     * identico: o cortado ja caia no continue do conteudo. */
    {
        float cu0 = (float)sp->content_x0 - 3.0f;
        float cu1 = (float)sp->content_x1 + 3.0f;
        float cv0 = (float)sp->content_y0 - 3.0f;
        float cv1 = (float)sp->content_y1 + 3.0f;
        float mnx = 1e9f, mxx = -1e9f, mny = 1e9f, mxy = -1e9f;
        int ci;
        if (flip) {
            float t = (float)sp->w - cu0;
            cu0 = (float)sp->w - cu1; cu1 = t;
        }
        for (ci = 0; ci < 4; ci++) {
            float uu = (ci & 1) ? cu1 : cu0;
            float vv = (ci & 2) ? cv1 : cv0;
            float lx = uu * dw / (float)sp->w - hw;
            float ly = vv * dh / (float)sp->h - hh;
            float rx = cs * lx - sn * ly;
            float ry = sn * lx + cs * ly;
            if (rx < mnx) mnx = rx;
            if (rx > mxx) mxx = rx;
            if (ry < mny) mny = ry;
            if (ry > mxy) mxy = ry;
        }
        if ((int)floorf(cx + mnx) - 2 > x0)
            x0 = (int)floorf(cx + mnx) - 2;
        if ((int)ceilf(cx + mxx) + 2 < x1)
            x1 = (int)ceilf(cx + mxx) + 2;
        if ((int)floorf(cy + mny) - 2 > y0)
            y0 = (int)floorf(cy + mny) - 2;
        if ((int)ceilf(cy + mxy) + 2 < y1)
            y1 = (int)ceilf(cy + mxy) + 2;
    }
    if (x1 <= 0 || y1 <= 0 || x0 >= dst_w || y0 >= dst_h) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > dst_w) x1 = dst_w;
    if (y1 > dst_h) y1 = dst_h;
    if (dst_w == RB4_FB_W && x1 > rb4_view_clip_x1)
        x1 = rb4_view_clip_x1;
    if (dst_h == RB4_FB_H && y1 > rb4_view_clip_y1)
        y1 = rb4_view_clip_y1;
    if (dst_h == RB4_FB_H && y1 > rb4_clip_y1) y1 = rb4_clip_y1;
    inv_dw = (float)sp->w / dw;
    inv_dh = (float)sp->h / dh;
    step_lx = cs * inv_dw;
    step_ly = -sn * inv_dh;
    for (y = y0; y < y1; y++) {
        uint32_t *drow = dst + y * dst_w;
        float rx = (float)ox0 + 0.5f - cx;
        float ry = (float)y + 0.5f - cy;
        float uo = (rx * cs + ry * sn + hw) * inv_dw;
        float vo = (-rx * sn + ry * cs + hh) * inv_dh;
        /* v138: u/v da linha a partir da origem original;
         * o aperto da bbox nao muda o arredondamento
         * acumulado (pixel identico, checksum v110). */
        float u = uo + step_lx * (float)(x0 - ox0);
        float v = vo + step_ly * (float)(x0 - ox0);
        /* v110: linha inteira fora do conteudo pula sem
         * varrer x (u/v da proxima linha vem da formula). */
        {
            float ue = u + step_lx * (float)(x1 - x0);
            float ve = v + step_ly * (float)(x1 - x0);
            float uu0 = flip ? (float)sp->w - u : u;
            float uu1 = flip ? (float)sp->w - ue : ue;
            if ((uu0 < (float)sp->content_x0 - 4.0f &&
                 uu1 < (float)sp->content_x0 - 4.0f) ||
                (uu0 > (float)sp->content_x1 + 4.0f &&
                 uu1 > (float)sp->content_x1 + 4.0f) ||
                (v < (float)sp->content_y0 - 4.0f &&
                 ve < (float)sp->content_y0 - 4.0f) ||
                (v > (float)sp->content_y1 + 4.0f &&
                 ve > (float)sp->content_y1 + 4.0f))
                continue;
        }
        /* v75: bilinear em ponto fixo inline (sample_bilinear
         * float por pixel era 64% do render da fase 10, corpos
         * girando grandes; mesmo resultado visual).
         * v135: u/v incrementais em ponto fixo 16.16, sem
         * floorf nem comparacoes float por pixel (waterMill
         * da fase 10: render ~4x as vizinhas). Pesos fx/fy
         * com o mesmo arredondamento de antes. */
        {
            int du_f = (int)(step_lx * 65536.0f +
                             (step_lx >= 0.0f ? 0.5f : -0.5f));
            int dv_f = (int)(step_ly * 65536.0f +
                             (step_ly >= 0.0f ? 0.5f : -0.5f));
            int u_f = (int)(uo * 65536.0f +
                            (uo >= 0.0f ? 0.5f : -0.5f)) +
                      (x0 - ox0) * du_f;
            int v_f = (int)(vo * 65536.0f +
                            (vo >= 0.0f ? 0.5f : -0.5f)) +
                      (x0 - ox0) * dv_f;
            int cx0_f = (sp->content_x0 - 3) * 65536;
            int cx1_f = (sp->content_x1 + 3) * 65536;
            int cy0_f = (sp->content_y0 - 3) * 65536;
            int cy1_f = (sp->content_y1 + 3) * 65536;
            int w_f = sp->w << 16, h_f = sp->h << 16;
        for (x = x0; x < x1; x++, u_f += du_f, v_f += dv_f) {
            int uu_f = flip ? w_f - u_f : u_f;
            int ix, iy, fx, fy;
            int xa, xb, ya, yb;
            unsigned int w00, w10, w01, w11, aa, rr, gg, bb;
            uint32_t p00, p10, p01, p11, px;
            if (uu_f < cx0_f || uu_f > cx1_f ||
                v_f < cy0_f || v_f > cy1_f)
                continue;
            if (uu_f < 0 || uu_f > w_f || v_f < 0 || v_f > h_f)
                continue;
            ix = (uu_f - 32768) >> 16;
            iy = (v_f - 32768) >> 16;
            fx = (((uu_f - 32768) & 0xFFFF) + 128) >> 8;
            fy = (((v_f - 32768) & 0xFFFF) + 128) >> 8;
            if (fx > 255) fx = 255;
            if (fy > 255) fy = 255;
            xa = ix < 0 ? 0 : (ix >= sp->w ? sp->w - 1 : ix);
            xb = ix + 1 < 0 ? 0 : (ix + 1 >= sp->w ? sp->w - 1
                                                   : ix + 1);
            ya = iy < 0 ? 0 : (iy >= sp->h ? sp->h - 1 : iy);
            yb = iy + 1 < 0 ? 0 : (iy + 1 >= sp->h ? sp->h - 1
                                                   : iy + 1);
            p00 = sp->px[(size_t)ya * sp->w + xa];
            p10 = sp->px[(size_t)ya * sp->w + xb];
            p01 = sp->px[(size_t)yb * sp->w + xa];
            p11 = sp->px[(size_t)yb * sp->w + xb];
            if (!(p00 | p10 | p01 | p11)) continue;
            /* v252: 4 taps iguais opacos = bilinear exato
             * dessa cor (interior plano de sprite girando). */
            if (p00 == p10 && p00 == p01 && p00 == p11 &&
                (p00 >> 24) == 255u) {
                drow[x] = p00;
                continue;
            }
            w00 = (unsigned int)((256 - fx) * (256 - fy));
            w10 = (unsigned int)(fx * (256 - fy));
            w01 = (unsigned int)((256 - fx) * fy);
            w11 = (unsigned int)(fx * fy);
            if ((p00 & p10 & p01 & p11) >> 24 == 255u) {
                /* interior opaco: bilinear direto, sem premult. */
                unsigned int ir = (((p00 >> 16) & 255u) * w00 +
                    ((p10 >> 16) & 255u) * w10 +
                    ((p01 >> 16) & 255u) * w01 +
                    ((p11 >> 16) & 255u) * w11 + 32768u) >> 16;
                unsigned int ig = (((p00 >> 8) & 255u) * w00 +
                    ((p10 >> 8) & 255u) * w10 +
                    ((p01 >> 8) & 255u) * w01 +
                    ((p11 >> 8) & 255u) * w11 + 32768u) >> 16;
                unsigned int ib = ((p00 & 255u) * w00 +
                    (p10 & 255u) * w10 + (p01 & 255u) * w01 +
                    (p11 & 255u) * w11 + 32768u) >> 16;
                drow[x] = 0xFF000000u | (ir << 16) | (ig << 8) | ib;
                continue;
            }
            aa = (p00 >> 24) * w00 + (p10 >> 24) * w10 +
                 (p01 >> 24) * w01 + (p11 >> 24) * w11;
            if (aa < 32768u) continue;
            rr = div255(((p00 >> 16) & 255u) * (p00 >> 24)) * w00 +
                 div255(((p10 >> 16) & 255u) * (p10 >> 24)) * w10 +
                 div255(((p01 >> 16) & 255u) * (p01 >> 24)) * w01 +
                 div255(((p11 >> 16) & 255u) * (p11 >> 24)) * w11;
            gg = div255(((p00 >> 8) & 255u) * (p00 >> 24)) * w00 +
                 div255(((p10 >> 8) & 255u) * (p10 >> 24)) * w10 +
                 div255(((p01 >> 8) & 255u) * (p01 >> 24)) * w01 +
                 div255(((p11 >> 8) & 255u) * (p11 >> 24)) * w11;
            bb = div255((p00 & 255u) * (p00 >> 24)) * w00 +
                 div255((p10 & 255u) * (p10 >> 24)) * w10 +
                 div255((p01 & 255u) * (p01 >> 24)) * w01 +
                 div255((p11 & 255u) * (p11 >> 24)) * w11;
            {
                unsigned int ia = (aa + 32768u) >> 16;
                unsigned int ir = (rr * 255u + aa / 2u) / aa;
                unsigned int ig = (gg * 255u + aa / 2u) / aa;
                unsigned int ib = (bb * 255u + aa / 2u) / aa;
                if (ia > 255u) ia = 255u;
                if (ir > 255u) ir = 255u;
                if (ig > 255u) ig = 255u;
                if (ib > 255u) ib = 255u;
                px = (ia << 24) | (ir << 16) | (ig << 8) | ib;
            }
            drow[x] = (px >> 24) == 255 ? px
                                        : blend_px(drow[x], px);
        }
        } /* v135 ponto fixo */
    }
}
static void blit_rot_to(uint32_t *dst, int dst_w, int dst_h,
                        const Rb4Sprite *sp, float cx, float cy,
                        float dw, float dh, float deg)
{
    blit_rot_flip_to(dst, dst_w, dst_h, sp, cx, cy, dw, dh, deg, 0);
}

/* Primitivas em coordenadas logicas 1280x720 sobre o framebuffer. */
static void blit(Rb4Game *g, const Rb4Sprite *sp,
                 float dx, float dy, float dw, float dh)
{
    blit_to(g->fb, RB4_FB_W, RB4_FB_H, sp,
            dx * RB4_FB_SCALE, dy * RB4_FB_SCALE,
            dw * RB4_FB_SCALE, dh * RB4_FB_SCALE);
}

/* v198: blit com alfa global (0..255) p/ o anjo surgir
 * transparente e ir ficando opaco. Copia p/ buffer estatico
 * com o alfa escalado; sprite maior que o buffer cai no
 * blit comum. no-tree-vectorize: mesmo cuidado VMX v162. */
__attribute__((optimize("no-tree-vectorize")))
static void blit_alpha(Rb4Game *g, const Rb4Sprite *sp,
                       float dx, float dy, float dw, float dh,
                       unsigned int alpha)
{
    static uint32_t buf[141 * 124];
    Rb4Sprite tmp;
    int i, n;
    if (!sp || !sp->px || alpha == 0) return;
    if (alpha >= 255 || sp->w * sp->h > 141 * 124) {
        blit(g, sp, dx, dy, dw, dh);
        return;
    }
    n = sp->w * sp->h;
    for (i = 0; i < n; i++) {
        uint32_t p = sp->px[i];
        unsigned int a = div255((p >> 24) * alpha);
        buf[i] = (a << 24) | (p & 0x00FFFFFFu);
    }
    tmp = *sp;
    tmp.px = buf;
    tmp.opaque = 0;
    blit(g, &tmp, dx, dy, dw, dh);
}

static void blit_flip(Rb4Game *g, const Rb4Sprite *sp,
                      float dx, float dy, float dw, float dh, int flip)
{
    blit_flip_to(g->fb, RB4_FB_W, RB4_FB_H, sp,
                 dx * RB4_FB_SCALE, dy * RB4_FB_SCALE,
                 dw * RB4_FB_SCALE, dh * RB4_FB_SCALE, flip);
}
static void blit_rot(Rb4Game *g, const Rb4Sprite *sp,
                     float cx, float cy, float dw, float dh, float deg)
{
    blit_rot_to(g->fb, RB4_FB_W, RB4_FB_H, sp,
                cx * RB4_FB_SCALE, cy * RB4_FB_SCALE,
                dw * RB4_FB_SCALE, dh * RB4_FB_SCALE, deg);
}
static void blit_rot_flip(Rb4Game *g, const Rb4Sprite *sp,
                          float cx, float cy, float dw, float dh,
                          float deg, int flip)
{
    blit_rot_flip_to(g->fb, RB4_FB_W, RB4_FB_H, sp,
                     cx * RB4_FB_SCALE, cy * RB4_FB_SCALE,
                     dw * RB4_FB_SCALE, dh * RB4_FB_SCALE, deg, flip);
}
/* Desenha sprite com ancora (dx,dy) no ponto (ax,ay) de tela,
 * girando em torno da ancora. Flip espelha a ancora. */
static void draw_sprite_anchor(Rb4Game *g, int sprite,
                               float ax, float ay,
                               float dw, float dh,
                               float dx, float dy,
                               float deg, int flip)
{
    const Rb4Sprite *sp;
    float ox, oy, rad, cs, sn, cx, cy;
    if (sprite < 0 || sprite >= g->sprite_count) return;
    sp = &g->sprites[sprite];
    if (dw <= 0.0f || dh <= 0.0f) return;
    if (!sp->px) {
        /* v125: sprite ausente/truncado (copia parcial) nao
         * vira objeto solido invisivel: retangulo visivel. */
        fill_rect(g, (int)(ax - dw * 0.5f), (int)(ay - dh * 0.5f),
                  (int)dw, (int)dh, 0xFF8A6D3Bu);
        return;
    }
    /* v127: culling pelo recorte do zoom, nao tela cheia */
    if (ax + dw < -80.0f || ax - dw > rb4_view_clip_x1 + 80.0f ||
        ay + dh < -80.0f || ay - dh > rb4_view_clip_y1 + 80.0f)
        return;
    if (flip) dx = 1.0f - dx;
    ox = (0.5f - dx) * dw;
    oy = (dy - 0.5f) * dh; /* dy Cocos: 0=baixo, 1=topo */
    if (deg > -0.01f && deg < 0.01f) {
        /* v74: sem rotacao, blit direto (nearest + blend). O
         * caminho bilinear da v73 custava ~70 ms/quadro nativo
         * somado ao fundo espelhado; no PPC era o travamento. */
        blit_flip(g, sp, ax + ox - dw * 0.5f, ay + oy - dh * 0.5f,
                  dw, dh, flip);
        return;
    }
    rad = deg * (float)M_PI / 180.0f;
    cs = cosf(rad); sn = sinf(rad);
    cx = ax + ox * cs - oy * sn;
    cy = ay + ox * sn + oy * cs;
    blit_rot_flip(g, sp, cx, cy, dw, dh, deg, flip);
}

/* ------------------------------------------------------------------ */
/* Caches das camadas estaticas (fundo/terreno/escadas/ponte/menu)     */
/* ------------------------------------------------------------------ */

static int span_kind(uint32_t px)
{
    unsigned int a = px >> 24;
    return a == 0 ? 0 : (a == 255 ? 1 : 2);
}

/* v74: escala bilinear em ponto fixo, sem divisao/float por pixel.
 * A v73 chamava sample_bilinear (float + divisao) para cada pixel
 * do cache de placement (ate ~5 Mpx por fase) e, pior, para cada
 * pixel do fundo espelhado e das entidades sem rotacao a cada
 * quadro: 70-115 ms/quadro medidos nativo nas fases 2+, o
 * travamento relatado no console. Aqui o bilinear vira construcao
 * unica de cache; por quadro so spans memcpy/blend.
 * u = (xx + 0.5 + offx) * sp->w / dw (idem v), alfa reto via
 * premultiplicado inteiro, igual ao sample_bilinear. */
static uint32_t *build_scaled_cache(const Rb4Sprite *sp,
                                    float dw, float dh,
                                    int cw, int ch,
                                    float offx, float offy, int flip)
{
    uint32_t *cache;
    int *x0a, *fxa, *y0a, *fya;
    int xx, yy;
    if (!sp || !sp->px || cw <= 0 || ch <= 0 || dw <= 0.0f || dh <= 0.0f)
        return NULL;
    /* v76: teto de sanidade do cache (maior placement real fica
     * muito abaixo disto); evita calloc gigante por dado ruim. */
    if ((double)cw * (double)ch > 33554432.0)
        return NULL;
    /* v169: zero=0 -- o loop abaixo escreve TODOS os pixels
     * (row[xx]=0 ou valor); o memset do cache inteiro (ate
     * ~25 MB na carga) era desperdicio pixel-identico. O
     * rotacionado continua com zero (pixels pulados). */
    cache = (uint32_t *)level_alloc((size_t)cw * (size_t)ch *
                                    sizeof(uint32_t), 0);
    /* v138: arrays temporarios reutilizaveis (grow-only) em vez
     * de 4 malloc/free por cache na carga (12-92 por fase).
     * Retido: dezenas de KB. Falha de realocacao = NULL, como
     * antes. Nao reentrante: construcao de cache e sequencial. */
    {
        static int *sx0, *sfx, *sy0, *sfy;
        static int capx, capy;
        /* v143: atribuir cada realloc bem-sucedido na hora; em
         * par, se o 2o falhasse o 1o bloco antigo ja tinha sido
         * liberado e o ponteiro estatico ficava pendurado (UB
         * na proxima carga sob OOM, mesma classe da v134). */
        if (cw > capx) {
            int *nx0 = (int *)realloc(sx0, (size_t)cw * sizeof(int));
            int *nfx;
            if (nx0) sx0 = nx0;
            nfx = (int *)realloc(sfx, (size_t)cw * sizeof(int));
            if (nfx) sfx = nfx;
            if (!nx0 || !nfx) { level_free(cache); return NULL; }
            capx = cw;
        }
        if (ch > capy) {
            int *ny0 = (int *)realloc(sy0, (size_t)ch * sizeof(int));
            int *nfy;
            if (ny0) sy0 = ny0;
            nfy = (int *)realloc(sfy, (size_t)ch * sizeof(int));
            if (nfy) sfy = nfy;
            if (!ny0 || !nfy) { level_free(cache); return NULL; }
            capy = ch;
        }
        x0a = sx0; fxa = sfx; y0a = sy0; fya = sfy;
    }
    if (!cache) return NULL;
    for (xx = 0; xx < cw; xx++) {
        float u = ((float)xx + 0.5f + offx) * (float)sp->w / dw - 0.5f;
        int x0 = (int)floorf(u);
        int fx = (int)((u - (float)x0) * 256.0f + 0.5f);
        if (fx > 255) fx = 255;
        if (flip) { x0 = sp->w - 2 - x0; fx = 256 - fx; if (fx > 255) fx = 255; }
        x0a[xx] = x0; fxa[xx] = fx;
    }
    for (yy = 0; yy < ch; yy++) {
        float v = ((float)yy + 0.5f + offy) * (float)sp->h / dh - 0.5f;
        int y0 = (int)floorf(v);
        int fy = (int)((v - (float)y0) * 256.0f + 0.5f);
        if (fy > 255) fy = 255;
        y0a[yy] = y0; fya[yy] = fy;
    }
    for (yy = 0; yy < ch; yy++) {
        int y0 = y0a[yy], fy = fya[yy];
        int ya = y0 < 0 ? 0 : (y0 >= sp->h ? sp->h - 1 : y0);
        int yb = y0 + 1 < 0 ? 0 : (y0 + 1 >= sp->h ? sp->h - 1 : y0 + 1);
        const uint32_t *ra = sp->px + (size_t)ya * sp->w;
        const uint32_t *rb = sp->px + (size_t)yb * sp->w;
        uint32_t *row = cache + (size_t)yy * cw;
        int wy0 = 256 - fy;
        for (xx = 0; xx < cw; xx++) {
            int x0 = x0a[xx], fx = fxa[xx];
            int xa = x0 < 0 ? 0 : (x0 >= sp->w ? sp->w - 1 : x0);
            int xb = x0 + 1 < 0 ? 0 : (x0 + 1 >= sp->w ? sp->w - 1 : x0 + 1);
            int wx0 = 256 - fx;
            unsigned int w00 = (unsigned int)(wx0 * wy0);
            unsigned int w10 = (unsigned int)(fx * wy0);
            unsigned int w01 = (unsigned int)(wx0 * fy);
            unsigned int w11 = (unsigned int)(fx * fy);
            uint32_t p00 = ra[xa], p10 = ra[xb], p01 = rb[xa], p11 = rb[xb];
            unsigned int a = (p00 >> 24) * w00 + (p10 >> 24) * w10 +
                             (p01 >> 24) * w01 + (p11 >> 24) * w11;
            unsigned int r, gg, b;
            if (a < 32768u) { row[xx] = 0; continue; }
            r = div255(((p00 >> 16) & 255u) * (p00 >> 24)) * w00 +
                div255(((p10 >> 16) & 255u) * (p10 >> 24)) * w10 +
                div255(((p01 >> 16) & 255u) * (p01 >> 24)) * w01 +
                div255(((p11 >> 16) & 255u) * (p11 >> 24)) * w11;
            gg = div255(((p00 >> 8) & 255u) * (p00 >> 24)) * w00 +
                 div255(((p10 >> 8) & 255u) * (p10 >> 24)) * w10 +
                 div255(((p01 >> 8) & 255u) * (p01 >> 24)) * w01 +
                 div255(((p11 >> 8) & 255u) * (p11 >> 24)) * w11;
            b = div255((p00 & 255u) * (p00 >> 24)) * w00 +
                div255((p10 & 255u) * (p10 >> 24)) * w10 +
                div255((p01 & 255u) * (p01 >> 24)) * w01 +
                div255((p11 & 255u) * (p11 >> 24)) * w11;
            {
                unsigned int ia = (a + 32768u) >> 16;
                unsigned int ir = (r * 255u + a / 2u) / a;
                unsigned int ig = (gg * 255u + a / 2u) / a;
                unsigned int ib = (b * 255u + a / 2u) / a;
                if (ia > 255u) ia = 255u;
                if (ir > 255u) ir = 255u;
                if (ig > 255u) ig = 255u;
                if (ib > 255u) ib = 255u;
                row[xx] = (ia << 24) | (ir << 16) | (ig << 8) | ib;
            }
        }
    }
    /* v138: x0a/fxa/y0a/fya sao buffers estaticos reutilizaveis */
    return cache;
}


/* Cache rotacionado em ponto fixo (placements do mundo 5 giram
 * 45/90/180 graus; bilinear float na carga travava a entrada). */
static uint32_t *build_scaled_cache_rot(const Rb4Sprite *sp,
                                        float dw, float dh,
                                        int cw, int ch, float deg)
{
    uint32_t *cache;
    float rad = deg * (float)M_PI / 180.0f;
    float cs = cosf(rad), sn = sinf(rad);
    float hw = dw * 0.5f, hh = dh * 0.5f;
    float inv_dw = (float)sp->w / dw;
    float inv_dh = (float)sp->h / dh;
    int xx, yy;
    if (!sp || !sp->px || cw <= 0 || ch <= 0 || dw <= 0.0f || dh <= 0.0f)
        return NULL;
    if ((double)cw * (double)ch > 33554432.0)
        return NULL;
    cache = (uint32_t *)level_alloc((size_t)cw * (size_t)ch *
                                    sizeof(uint32_t), 1);
    if (!cache) return NULL;
    for (yy = 0; yy < ch; yy++) {
        uint32_t *row = cache + (size_t)yy * cw;
        float ry = (float)yy + 0.5f - ch * 0.5f;
        float rx0 = 0.5f - cw * 0.5f;
        float u = (rx0 * cs + ry * sn + hw) * inv_dw - 0.5f;
        float v = (-rx0 * sn + ry * cs + hh) * inv_dh - 0.5f;
        float du = cs * inv_dw, dv = -sn * inv_dh;
        for (xx = 0; xx < cw; xx++, u += du, v += dv) {
            int x0 = (int)floorf(u), y0 = (int)floorf(v);
            int fx = (int)((u - (float)x0) * 256.0f + 0.5f);
            int fy = (int)((v - (float)y0) * 256.0f + 0.5f);
            int xa, xb, ya, yb;
            unsigned int w00, w10, w01, w11, a, r, gg, b;
            uint32_t p00, p10, p01, p11;
            if (u < -0.5f || v < -0.5f ||
                u > (float)sp->w - 0.5f || v > (float)sp->h - 0.5f)
                continue;
            if (fx > 255) fx = 255;
            if (fy > 255) fy = 255;
            xa = x0 < 0 ? 0 : (x0 >= sp->w ? sp->w - 1 : x0);
            xb = x0 + 1 < 0 ? 0 : (x0 + 1 >= sp->w ? sp->w - 1 : x0 + 1);
            ya = y0 < 0 ? 0 : (y0 >= sp->h ? sp->h - 1 : y0);
            yb = y0 + 1 < 0 ? 0 : (y0 + 1 >= sp->h ? sp->h - 1 : y0 + 1);
            p00 = sp->px[(size_t)ya * sp->w + xa];
            p10 = sp->px[(size_t)ya * sp->w + xb];
            p01 = sp->px[(size_t)yb * sp->w + xa];
            p11 = sp->px[(size_t)yb * sp->w + xb];
            w00 = (unsigned int)((256 - fx) * (256 - fy));
            w10 = (unsigned int)(fx * (256 - fy));
            w01 = (unsigned int)((256 - fx) * fy);
            w11 = (unsigned int)(fx * fy);
            a = (p00 >> 24) * w00 + (p10 >> 24) * w10 +
                (p01 >> 24) * w01 + (p11 >> 24) * w11;
            if (a < 32768u) continue;
            r = div255(((p00 >> 16) & 255u) * (p00 >> 24)) * w00 +
                div255(((p10 >> 16) & 255u) * (p10 >> 24)) * w10 +
                div255(((p01 >> 16) & 255u) * (p01 >> 24)) * w01 +
                div255(((p11 >> 16) & 255u) * (p11 >> 24)) * w11;
            gg = div255(((p00 >> 8) & 255u) * (p00 >> 24)) * w00 +
                 div255(((p10 >> 8) & 255u) * (p10 >> 24)) * w10 +
                 div255(((p01 >> 8) & 255u) * (p01 >> 24)) * w01 +
                 div255(((p11 >> 8) & 255u) * (p11 >> 24)) * w11;
            b = div255((p00 & 255u) * (p00 >> 24)) * w00 +
                div255((p10 & 255u) * (p10 >> 24)) * w10 +
                div255((p01 & 255u) * (p01 >> 24)) * w01 +
                div255((p11 & 255u) * (p11 >> 24)) * w11;
            {
                unsigned int ia = (a + 32768u) >> 16;
                unsigned int ir = (r * 255u + a / 2u) / a;
                unsigned int ig = (gg * 255u + a / 2u) / a;
                unsigned int ib = (b * 255u + a / 2u) / a;
                if (ia > 255u) ia = 255u;
                if (ir > 255u) ir = 255u;
                if (ig > 255u) ig = 255u;
                if (ib > 255u) ib = 255u;
                row[xx] = (ia << 24) | (ir << 16) | (ig << 8) | ib;
            }
        }
    }
    return cache;
}

static int span_kind(uint32_t px);

static Rb4Span *build_spans(const uint32_t *cache, int cw, int ch,
                            int *out_count)
{
    int x, y, count = 0, idx = 0;
    Rb4Span *spans;
    *out_count = 0;
    /* v76: Rb4Span guarda y/x em short; cache maior que isso
     * truncaria coordenadas e desenharia fora do framebuffer.
     * Sem spans, quem chamou libera o cache e usa o desenho
     * direto. */
    if (!cache || cw <= 0 || ch <= 0 || cw > 32767 || ch > 32767)
        return NULL;
    for (y = 0; y < ch; y++) {
        const uint32_t *row = cache + (size_t)y * cw;
        int kind = span_kind(row[0]);
        for (x = 1; x < cw; x++) {
            int k = span_kind(row[x]);
            if (k != kind) { if (kind) count++; kind = k; }
        }
        if (kind) count++; /* v106 sem spans transparentes */
    }
    spans = (Rb4Span *)level_alloc((size_t)count * sizeof(Rb4Span), 0);
    if (!spans) return NULL;
    for (y = 0; y < ch; y++) {
        const uint32_t *row = cache + (size_t)y * cw;
        int start = 0;
        int kind = span_kind(row[0]);
        for (x = 1; x <= cw; x++) {
            int k = x < cw ? span_kind(row[x]) : -1;
            if (k != kind) {
                if (kind) {
                    spans[idx].y = (short)y;
                    spans[idx].x0 = (short)start;
                    spans[idx].x1 = (short)x;
                    spans[idx].kind = (unsigned char)kind;
                    idx++;
                }
                start = x;
                kind = k;
            }
        }
    }
    *out_count = idx;
    return spans;
}

/* Desenha cache por spans em (dx,dy) inteiros do framebuffer.
 * v162: no-tree-vectorize OBRIGATORIO (idem draw_placement_clip).
 * Sem ele o xenon-gcc vetoriza o blend dos spans kind2 e gera
 * loop VMX que le v3-v8 nunca escritos (os produtos canal*alfa
 * somem): apos 2 grupos de 4 px os registradores zeram por
 * vslw <<16 repetido e todo pixel semitransparente vira
 * 0xFF000000 -- as barras pretas longas da foto da fase 2.
 * Reproduzido em funcao isolada e auditado nos ELFs v159/v161
 * (4 variantes). Nao remover sem auditar o ELF da variante. */
#if defined(__GNUC__)
__attribute__((optimize("no-tree-vectorize")))
#endif
static void draw_cache_spans(Rb4Game *g, const uint32_t *cache,
                             const Rb4Span *spans, int span_count,
                             int cw, int ch, int dx, int dy)
{
    int i, lo = 0, hi = span_count, first_y = -dy;
    if (!cache || !spans) return;
    if (dx + cw <= 0 || dx >= RB4_FB_W || dy + ch <= 0 || dy >= RB4_FB_H)
        return;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (spans[mid].y < first_y) lo = mid + 1;
        else hi = mid;
    }
    for (i = lo; i < span_count; i++) {
        const Rb4Span *sn = &spans[i];
        const uint32_t *srow;
        uint32_t *drow;
        int y, x0, x1;
        if (sn->kind == 0) continue;
        y = dy + sn->y;
        if (y >= rb4_view_clip_y1) break;
        if (y < 0) continue;
        x0 = dx + sn->x0;
        x1 = dx + sn->x1;
        if (x1 <= 0 || x0 >= rb4_view_clip_x1) continue;
        if (x0 < 0) x0 = 0;
        if (x1 > rb4_view_clip_x1) x1 = rb4_view_clip_x1;
        if (x1 <= x0) continue;
        srow = cache + (size_t)sn->y * cw;
        drow = g->fb + (size_t)y * RB4_FB_W;
        if (sn->kind == 1) {
            span_copy_px(drow + x0, srow + (x0 - dx), x1 - x0);
        } else {
            int x;
            for (x = x0; x < x1; x++)
                drow[x] = blend_px2(drow[x], srow[x - dx]);
        }
    }
}

static void maybe_release_sprite_source(Rb4Game *g, int idx,
                                        int fundo_recarrega);

/* v74: fundo pre-escalado uma vez por fase. Sem isto, cada quadro
 * redesenhava ~1 Mpx de fundo com bilinear float (o travamento). */
static float bg_cover_scale(Rb4Background *B, float w, float h)
{
    /* v81: fundo cobre 1280x720 numa camada so (sem repetir:
     * nada de dois sois nem faixa vazia). Tile do m5 mantem
     * repeticao de textura, so um pouco maior. */
    float sx, sy;
    if (B->tile_mode) return 1.3333f;
    sx = 1440.0f / w;
    sy = sx;
    if (B->back2_anchor == 2 && h * sy < (float)RB4_SCREEN_H)
        sy = (float)RB4_SCREEN_H / h;
    return sx > sy ? sx : sy;
}
static void build_bg_caches(Rb4Game *g)
{
    Rb4Background *B = &g->level.background;
    int slot;
    if (!B->present) return;
    for (slot = 0; slot < 4; slot++) {
        int sprite, flip = slot & 1;
        float w, h;
        int cw, ch;
        const Rb4Sprite *sp;
        float scale;
        if (B->cache[slot]) continue;
        if (B->tile_mode && slot > 0) continue;
        if (!B->tile_mode && (slot & 1)) continue; /* sem espelho */
        sprite = slot < 2 ? B->back1_sprite : B->back2_sprite;
        if (slot >= 2 && B->back2_anchor == 2) continue;
        w = B->tile_mode ? B->tile_w : (slot < 2 ? B->back1_w : B->back2_w);
        h = B->tile_mode ? B->tile_h : (slot < 2 ? B->back1_h : B->back2_h);
        if (sprite < 0 || sprite >= g->sprite_count || w <= 0.0f || h <= 0.0f)
            continue;
        sp = &g->sprites[sprite];
        /* v151: fonte do fundo so entra agora, na hora do
         * cache dela (antes era lida junto com todas as
         * fontes da fase em load_level e ficava retida). */
        if (!sp->px && !sp->scaled &&
            sprite >= g->base_sprite_count &&
            sp->w > 0 && sp->h > 0) {
            load_transient_next = sprite_source_deferred(g, sprite);
            load_sprite_pixels(g, &g->sprites[sprite]);
            load_transient_next = 0;
        }
        if (!sp->px) continue;
        scale = bg_cover_scale(B, w, h);
        cw = (int)ceilf(w * scale);
        ch = (int)ceilf(h * scale);
        B->cache[slot] = build_scaled_cache(sp, w * scale, h * scale,
                                            cw, ch, 0.0f, 0.0f, flip);
        if (!B->cache[slot]) {
            transient_source_done(g, sprite, 0);
            continue;
        }
        B->cache_w[slot] = cw;
        B->cache_h[slot] = ch;
        B->spans[slot] = build_spans(B->cache[slot], cw, ch,
                                     &B->span_count[slot]);
        if (!B->spans[slot]) {
            level_free(B->cache[slot]);
            B->cache[slot] = NULL;
            B->cache_w[slot] = B->cache_h[slot] = 0;
        }
        /* v77: fonte do fundo liberada assim que os slots dela
         * estao prontos, sem esperar o resto da carga. */
        transient_source_done(g, sprite, B->cache[slot] != NULL);
        maybe_release_sprite_source(g, sprite, 0);
    }
}

/* v74: libera a fonte (.argb descomprimido) de sprites de fase que
 * ja viraram cache e nao sao usados por nenhuma entidade. Antes,
 * fonte + cache ficavam residentes juntos (duplicado): fases do
 * mundo 5 passavam de 60 MiB so de arte na arena de 96 MB, com
 * fragmentacao ao trocar de fase -- o crash ao testar outras
 * fases. Sprite sem cache (pequeno, desenho direto) mantem a
 * fonte. */
static int sprite_used_by_entity(Rb4Game *g, int idx)
{
    Rb4Level *lv = &g->level;
    int i;
    /* Fundo nao entra aqui: quem chama checa os slots do fundo
     * (maybe_release_sprite_source) ou ja construiu os caches. */
    for (i = 0; i < lv->body_count; i++)
        if (lv->bodies[i].sprite == idx) return 1;
    for (i = 0; i < lv->enemy_count; i++)
        if (lv->enemies[i].sprite == idx ||
            lv->enemies[i].sprite2 == idx ||
            lv->enemies[i].sprite0 == idx) return 1;
    for (i = 0; i < lv->spring_count; i++)
        if (lv->springs[i].sprite == idx) return 1;
    for (i = 0; i < lv->hazard_count; i++)
        if (lv->hazards[i].sprite == idx) return 1;
    for (i = 0; i < lv->crate_count; i++)
        if (lv->crates[i].sprite == idx) return 1;
    for (i = 0; i < lv->special_count; i++)
        if (lv->specials[i].sprite == idx) return 1;
    for (i = 0; i < lv->conveyor_count; i++)
        if (lv->conveyors[i].wheel_sprite == idx) return 1;
    for (i = 0; i < lv->particle_count; i++)
        if (lv->particles[i].sprite == idx) return 1;
    if (lv->boss.sprite == idx || lv->boss.angry_sprite == idx)
        return 1;
    for (i = 0; i < 10; i++) /* v126: cansado tambem */
        if (lv->boss.tired_sprite[i] == idx) return 1;
    for (i = 0; i < 28; i++) /* v209: quadros do chefe 45 */
        if (lv->boss.anim_sprite[i] == idx) return 1;
    return 0;
}

/* v77: libera a fonte (.argb descomprimido) de um sprite de fase
 * assim que nada mais precisa dela: todo placement com o sprite ja
 * tem cache (ou vai compartilhar um identico), os slots do fundo
 * estao prontos e nenhuma entidade usa o sprite. Antes, fontes e
 * caches de TODA a fase ficavam residentes ao mesmo tempo ate o
 * fim da carga (pico ~65 MB na transicao 1->2, janela do hang da
 * v76 no console); intercalando, o pico cai para ~50 MB.
 * v151: fundo_recarrega=1 (build_caches agrupado) libera a
 * fonte mesmo com o cache de fundo ainda pendente:
 * build_bg_caches le a fonte de novo na hora dele, entao a
 * fonte grande nao fica retida entre os placements e o fundo.
 * Com 0 (fundo/caches adiados), o comportamento e o da v77. */
static void maybe_release_sprite_source(Rb4Game *g, int idx,
                                        int fundo_recarrega)
{
    /* v152: reversao estilo v71/v72 (ultimas que jogavam no
     * console do Lucas): fonte + cache coexistem ate o proximo
     * free_level_art. Liberar a fonte apos o cache (v74/v77/
     * v151) criava ciclos repetidos de free/malloc de fontes
     * gigantes na construcao dos caches da fase anterior --
     * o churn imediatamente antes da transicao onde o console
     * trava, no primeiro malloc/fopen apos a liberacao em
     * massa. Pico maior, mas dentro da arena de 96 MB
     * (pior fase ~86 MB estimado). Causa nao provada: se
     * travar de novo, fase-parse/fase-sprite1 dizem onde. */
    (void)g; (void)idx; (void)fundo_recarrega;
    return;
    Rb4Level *lv = &g->level;
    Rb4Background *B = &lv->background;
    int j, k;
    if (idx < g->base_sprite_count || idx >= g->sprite_count)
        return;
    if (!g->sprites[idx].px)
        return;
    if (sprite_used_by_entity(g, idx))
        return;
    if (B->present && !fundo_recarrega) {
        if (idx == B->back1_sprite && !B->cache[0])
            return;
        if (idx == B->back2_sprite && B->back2_anchor != 2 &&
            !B->cache[2])
            return;
    }
    for (j = 0; j < lv->placement_count; j++) {
        Rb4Placement *pl = &lv->placements[j];
        int shares = 0;
        if (pl->sprite != idx || pl->cache)
            continue;
        if (pl->w < 24.0f && pl->h < 24.0f && pl->repeat_x <= 0.0f)
            return; /* minusculo: desenho direto usa a fonte */
        for (k = 0; k < lv->placement_count; k++) {
            Rb4Placement *o = &lv->placements[k];
            if (o->cache && o->sprite == idx &&
                fabsf(o->w - pl->w) < 1.0f &&
                fabsf(o->h - pl->h) < 1.0f &&
                fabsf(o->rot_deg - pl->rot_deg) < 0.5f &&
                fabsf(o->repeat_x - pl->repeat_x) < 1.0f) {
                shares = 1;
                break;
            }
        }
        if (!shares)
            return; /* ainda vai construir cache proprio */
    }
    level_free(g->sprites[idx].px);
    g->sprites[idx].px = NULL;
}

static void release_placement_sources(Rb4Game *g)
{
    /* v152: no-op, mesmo motivo de maybe_release_sprite_source
     * (estilo v71: fonte retida ate free_level_art). */
    (void)g;
    return;
    Rb4Level *lv = &g->level;
    int i, j;
    for (i = 0; i < lv->placement_count; i++) {
        Rb4Placement *pl = &lv->placements[i];
        int idx = pl->sprite;
        int all_cached = 1;
        if (idx < g->base_sprite_count || idx >= g->sprite_count)
            continue;
        if (!g->sprites[idx].px) continue;
        /* So libera se todo placement com este sprite tem cache. */
        for (j = 0; j < lv->placement_count; j++) {
            if (lv->placements[j].sprite == idx &&
                !lv->placements[j].cache) {
                all_cached = 0;
                break;
            }
        }
        if (!all_cached) continue;
        if (sprite_used_by_entity(g, idx)) continue;
        level_free(g->sprites[idx].px);
        g->sprites[idx].px = NULL;
    }
    /* Fundo: fonte so serve para construir o cache. */
    {
        int backs[2];
        backs[0] = lv->background.back1_sprite;
        backs[1] = lv->background.back2_sprite;
        for (i = 0; i < 2; i++) {
            int idx = backs[i];
            int slot = i * 2;
            if (idx < g->base_sprite_count || idx >= g->sprite_count)
                continue;
            if (!lv->background.cache[slot]) continue;
            if (!g->sprites[idx].px) continue;
            /* v77: nao libera se entidade usa o sprite (antes so
             * checava placements: UAF se back = sprite de entidade). */
            if (sprite_used_by_entity(g, idx)) continue;
            /* Nao libera se algum placement usa o sprite. */
            {
                int used = 0;
                for (j = 0; j < lv->placement_count; j++)
                    if (lv->placements[j].sprite == idx &&
                        !lv->placements[j].cache)
                        used = 1;
                if (used) continue;
            }
            level_free(g->sprites[idx].px);
            g->sprites[idx].px = NULL;
        }
    }
}

static void build_placement_cache(Rb4Game *g, Rb4Placement *pl)
{
    const Rb4Sprite *sp;
    if (pl->sprite < 0 || pl->sprite >= g->sprite_count) return;
    sp = &g->sprites[pl->sprite];
    if (!sp->px) return;
    /* repeatX: cache de um tile, repetido clipado no desenho. */
    float tile_w = pl->repeat_x > 0.0f && pl->rot_deg == 0.0f
                       ? (pl->repeat_x < pl->w ? pl->repeat_x : pl->w)
                       : pl->w;
    float dw = tile_w * RB4_FB_SCALE, dh = pl->h * RB4_FB_SCALE;
    float rad = pl->rot_deg * (float)M_PI / 180.0f;
    float cs = fabsf(cosf(rad)), sn = fabsf(sinf(rad));
    float ext_x = dw * 0.5f * cs + dh * 0.5f * sn;
    float ext_y = dw * 0.5f * sn + dh * 0.5f * cs;
    pl->cache_w = (int)ceilf(ext_x * 2.0f) + 2;
    pl->cache_h = (int)ceilf(ext_y * 2.0f) + 2;
    pl->cache_ox = -ext_x / RB4_FB_SCALE - 1.0f;
    pl->cache_oy = -ext_y / RB4_FB_SCALE - 1.0f;
    if (pl->rot_deg > -0.01f && pl->rot_deg < 0.01f) {
        /* v74: bilinear inteiro (todos os placements v73 tem
         * rotacao 0); mesmo mapeamento de antes. */
        pl->cache = build_scaled_cache(
            sp, dw, dh, pl->cache_w, pl->cache_h,
            -pl->cache_w * 0.5f + dw * 0.5f,
            -pl->cache_h * 0.5f + dh * 0.5f, 0);
        if (!pl->cache) { pl->cache_w = pl->cache_h = 0; return; }
    } else {
        pl->cache = build_scaled_cache_rot(sp, dw, dh,
                                           pl->cache_w, pl->cache_h,
                                           pl->rot_deg);
        if (!pl->cache) { pl->cache_w = pl->cache_h = 0; return; }
    }
    pl->spans = build_spans(pl->cache, pl->cache_w, pl->cache_h,
                            &pl->span_count);
    if (!pl->spans) {
        level_free(pl->cache);
        pl->cache = NULL;
        pl->cache_w = pl->cache_h = 0;
        return;
    }
}

/* v151: caches agrupados por sprite grande: carrega a fonte,
 * constroi todos os caches dela (na ordem original dos
 * placements, mesmo compartilhamento de cache identico) e
 * libera a fonte antes do proximo sprite. Antes, todas as
 * fontes da fase eram lidas em load_level e ficavam retidas
 * juntas (fase 2: 15,3 MB) ate os caches comecarem, e
 * placements intercalados de sprites diferentes mantinham
 * varias fontes grandes vivas ao mesmo tempo. O conteudo de
 * cada cache e o mesmo (mesma fonte, mesmo tamanho/rotacao):
 * render pixel-identico. Retorna -1 se a fonte de algum
 * placement com cache faltou (v128: copia parcial); falha de
 * alocacao do cache mantem a fonte p/ desenho direto e nao
 * recusa a fase, como antes. */
static int build_caches(Rb4Game *g)
{
    int i, j, k, faltou = 0;
    for (i = 0; i < g->level.placement_count; i++)
        if (!g->level.placements[i].cache)
            g->level.placements[i].cache_shared = 0;
    for (i = 0; i < g->level.placement_count; i++) {
        Rb4Placement *pl = &g->level.placements[i];
        int idx = pl->sprite, ja_agrupado = 0;
        if (pl->w < 24.0f && pl->h < 24.0f &&
            pl->repeat_x <= 0.0f)
            continue; /* direto (minusculo) */
        for (j = 0; j < i; j++) {
            Rb4Placement *o = &g->level.placements[j];
            if (o->sprite == idx &&
                !(o->w < 24.0f && o->h < 24.0f &&
                  o->repeat_x <= 0.0f)) {
                ja_agrupado = 1;
                break;
            }
        }
        if (ja_agrupado)
            continue; /* grupo deste sprite ja foi feito */
        /* Fonte adiada entra so agora (sprite de entidade ou
         * base ja esta residente; nao recarrega). */
        {
            int precisa = 0;
            for (j = 0; j < g->level.placement_count; j++) {
                Rb4Placement *p2 = &g->level.placements[j];
                if (p2->sprite == idx && !p2->cache &&
                    !(p2->w < 24.0f && p2->h < 24.0f &&
                      p2->repeat_x <= 0.0f))
                    precisa = 1;
            }
            if (precisa && idx >= g->base_sprite_count &&
                idx < g->sprite_count &&
                !g->sprites[idx].px && !g->sprites[idx].scaled &&
                g->sprites[idx].w > 0 && g->sprites[idx].h > 0) {
                load_transient_next =
                    sprite_source_deferred(g, idx);
                load_sprite_pixels(g, &g->sprites[idx]);
                load_transient_next = 0;
            }
        }
        for (j = 0; j < g->level.placement_count; j++) {
            Rb4Placement *p2 = &g->level.placements[j];
            if (p2->sprite != idx)
                continue;
            if (p2->w < 24.0f && p2->h < 24.0f &&
                p2->repeat_x <= 0.0f)
                continue; /* direto (minusculo) */
            if (p2->cache)
                continue; /* ja pronto (chamada repetida) */
            for (k = 0; k < j; k++) {
                Rb4Placement *o = &g->level.placements[k];
                if (o->cache && o->sprite == idx &&
                    fabsf(o->w - p2->w) < 1.0f &&
                    fabsf(o->h - p2->h) < 1.0f &&
                    fabsf(o->rot_deg - p2->rot_deg) < 0.5f &&
                    fabsf(o->repeat_x - p2->repeat_x) < 1.0f) {
                    p2->cache = o->cache; p2->spans = o->spans;
                    p2->cache_w = o->cache_w;
                    p2->cache_h = o->cache_h;
                    p2->cache_ox = o->cache_ox;
                    p2->cache_oy = o->cache_oy;
                    p2->span_count = o->span_count;
                    p2->cache_shared = 1;
                    break;
                }
            }
            if (!p2->cache_shared)
                build_placement_cache(g, p2);
        }
        /* Fonte liberada ja, antes do proximo sprite grande;
         * se ela tambem e fundo, build_bg_caches recarrega. */
        {
            int all_cached = 1;
            for (j = 0; j < g->level.placement_count; j++) {
                Rb4Placement *p2 = &g->level.placements[j];
                if (p2->sprite == idx && !p2->cache &&
                    !(p2->w < 24.0f && p2->h < 24.0f &&
                      p2->repeat_x <= 0.0f))
                    all_cached = 0;
            }
            transient_source_done(g, idx, all_cached);
        }
        maybe_release_sprite_source(g, idx, 1);
    }
    for (i = 0; i < g->level.placement_count; i++) {
        Rb4Placement *pl = &g->level.placements[i];
        int idx = pl->sprite;
        if (pl->w < 24.0f && pl->h < 24.0f &&
            pl->repeat_x <= 0.0f)
            continue;
        if (!pl->cache && idx >= 0 && idx < g->sprite_count &&
            !g->sprites[idx].px && !g->sprites[idx].scaled)
            faltou = 1; /* v128: fonte do placement faltou */
    }
    return faltou ? -1 : 0;
}

/* Telas cheias (menu/personagens/config) do idioma carregado, ja no
 * tamanho do framebuffer: por quadro e um memcpy. As telas ja sao
 * 1280x720, entao o buffer e transferido sem copia nem alocacao
 * extra. Slots de outros idiomas (px NULL) sao ignorados. */
static void build_screen_caches(Rb4Game *g)
{
    int i;
    for (i = 0; i < g->sprite_count; i++) {
        Rb4Sprite *sp = &g->sprites[i];
        if (screen_language_of(sp->name) < 0 || !sp->px || sp->scaled)
            continue;
        sp->scaled_w = RB4_FB_W;
        sp->scaled_h = RB4_FB_H;
        if (sp->w == RB4_FB_W && sp->h == RB4_FB_H) {
            sp->scaled = sp->px;
            sp->px = NULL;
        } else {
            sp->scaled = (uint32_t *)malloc(
                (size_t)RB4_FB_W * RB4_FB_H * sizeof(uint32_t));
            if (sp->scaled) {
                blit_to(sp->scaled, RB4_FB_W, RB4_FB_H, sp, 0.0f, 0.0f,
                        (float)RB4_FB_W, (float)RB4_FB_H);
                screen_ptr_release(sp->px); /* v164 */
                sp->px = NULL;
            }
        }
    }
}

/* Troca as telas cheias residentes para o idioma atual: libera as
 * antigas e le as novas do disco. Falha de leitura nao derruba o
 * jogo: a tela que faltar cai no fundo solido do render. */
static void reload_screens(Rb4Game *g)
{
    int i, lang = g->language, falhas = 0;
    if (lang < 0 || lang >= RB4_LANG_COUNT)
        lang = RB4_LANG_PT;
    /* v134+v164: falha neste idioma nao retenta a cada
     * quadro/troca de estado (fopen+log com flush no render,
     * em copia parcial). A tentativa e rearmada quando as
     * telas sao liberadas de verdade (release_menu_screens,
     * ao ir p/ seletor/gameplay) ou o idioma muda e volta.
     * Antes o sentinela -2 limpava o bloqueio aqui e um
     * reload parcial retentava (e logava) a cada quadro. */
    if (screens_fail_lang == lang)
        return;
    {
        int achadas = 0;
        for (i = 0; i < g->sprite_count; i++)
            if (screen_language_of(g->sprites[i].name) == lang)
                achadas++;
        if (achadas < 3) { /* v134: slot nem existe */
            falhas++;
            progress(g, "tela-faltou", achadas, 3);
        }
    }
    progress(g, "telas-idioma", 0, 3);
    load_screen_next = 1; /* v164: blocos da transitoria */
    /* v126: carrega as novas ANTES de liberar as antigas; em
     * copia parcial o fallback anterior (PT) nao some. */
    for (i = 0; i < g->sprite_count; i++) {
        Rb4Sprite *sp = &g->sprites[i];
        if (screen_language_of(sp->name) != lang || sp->px ||
            sp->scaled)
            continue;
        if (load_sprite_pixels(g, sp) != 0) {
            progress(g, "tela-faltou", i, g->sprite_count);
            falhas++;
        }
    }
    if (!falhas) {
        for (i = 0; i < g->sprite_count; i++) {
            Rb4Sprite *sp = &g->sprites[i];
            int l = screen_language_of(sp->name);
            if (l < 0 || l == lang)
                continue;
            screen_ptr_release(sp->px); /* v164 */
            screen_ptr_release(sp->scaled);
            sp->px = NULL;
            sp->scaled = NULL;
            sp->scaled_w = sp->scaled_h = 0;
        }
        g->screens_language = lang;
    }
    if (falhas) {
        /* v141 (copia parcial): libera telas de idiomas que
         * nao sao o atual nem o fallback PT; alternar ES<->EN
         * com telas faltando acumulava ~31 MiB residentes. */
        for (i = 0; i < g->sprite_count; i++) {
            Rb4Sprite *sp = &g->sprites[i];
            int l = screen_language_of(sp->name);
            if (l < 0 || l == lang || l == RB4_LANG_PT)
                continue;
            screen_ptr_release(sp->px); /* v164 */
            screen_ptr_release(sp->scaled);
            sp->px = NULL;
            sp->scaled = NULL;
            sp->scaled_w = sp->scaled_h = 0;
        }
    }
    if (falhas && lang != RB4_LANG_PT) {
        /* v134: tela do idioma salvo faltando (copia parcial):
         * carrega a equivalente PT, senao o menu abria so com
         * ceu azul e anel, sem rotulos (o fallback do render
         * ja existia, mas a PT nunca era lida). */
        for (i = 0; i < g->sprite_count; i++) {
            Rb4Sprite *sp = &g->sprites[i];
            if (screen_language_of(sp->name) != RB4_LANG_PT ||
                sp->px || sp->scaled)
                continue;
            load_sprite_pixels(g, sp);
        }
    }
    load_screen_next = 0;
    build_screen_caches(g);
    if (falhas) screens_fail_lang = lang;
    else screens_fail_lang = -1;
    progress(g, "telas-idioma-prontas", 3, 3);
}

/* Carrega (sob demanda) so a tela do seletor do mundo/idioma atual,
 * liberando qualquer outra tela do seletor residente. Falha de
 * leitura nao derruba: o render cai num fundo solido com a grade. */
static void ensure_selector_screen(Rb4Game *g)
{
    static const char *const suf[RB4_LANG_COUNT] = { "pt", "es", "en" };
    char name[48];
    int i, idx, lang = g->language;
    if (lang < 0 || lang >= RB4_LANG_COUNT) lang = RB4_LANG_PT;
    if (g->selector_world_loaded == g->selector_world &&
        g->selector_lang_loaded == lang)
        return;
    /* v126: falha anterior neste mundo/idioma: nao retenta por
     * quadro (fopen no render); retenta ao trocar mundo/idioma
     * ou reentrar no seletor (marcador limpo fora dele). */
    if (g->selector_world_loaded == -2 - g->selector_world &&
        g->selector_lang_loaded == lang)
        return;
    progress(g, "seletor", g->selector_world, RB4_WORLD_COUNT);
    release_menu_screens(g); /* v158: margem p/ tela do seletor */
    /* v76 (trava no seletor no console, log v75 parando em
     * "etapa seletor"): a tela do seletor (3,5 MiB + buffer do
     * arquivo) nao disputa mais heap com a arte/caches da fase
     * residente (fase 1 no boot: ~12 MiB de caches; fases dos
     * mundos 2-5: dezenas de MiB). Libera a arte da fase antes de
     * carregar a tela e marca a fase como nao residente:
     * rb4_load_level/rb4_start_level recarregam ao escolher a fase
     * (mesmo caminho ja usado ao trocar de fase). Visual e
     * gameplay nao mudam; so a carga acontece na escolha. */
    free_level_art(g);
    g->loaded_level = -1;
    g->caches_next = g->level.placement_count;
    progress(g, "seletor-carregando", g->selector_world,
             RB4_WORLD_COUNT);
    for (i = 0; i < g->sprite_count; i++) {
        int w, l;
        Rb4Sprite *sp = &g->sprites[i];
        if (!selector_screen_of(sp->name, &w, &l)) continue;
        screen_ptr_release(sp->px); /* v164 */
        screen_ptr_release(sp->scaled);
        sp->px = NULL;
        sp->scaled = NULL;
        sp->scaled_w = sp->scaled_h = 0;
    }
    snprintf(name, sizeof(name), "rb4-seletor-m%d-%s",
             g->selector_world + 1, suf[lang]);
    idx = rb4_sprite_index(g, name);
    /* v131: copia parcial -- tela do idioma faltando cai p/ PT
     * do mesmo mundo (como menu/abas), em vez de fundo verde
     * sem numeros/titulo. */
    {
        /* v136: copia parcial -- nao tentar o mesmo fopen 2x
         * na mesma entrada (PT faltando). */
        int load_ok;
        load_screen_next = 1; /* v164: bloco da transitoria */
        load_ok = idx >= 0 &&
                      load_sprite_pixels(g, &g->sprites[idx]) == 0;
        if (!load_ok && lang != RB4_LANG_PT) {
            snprintf(name, sizeof(name), "rb4-seletor-m%d-pt",
                     g->selector_world + 1);
            idx = rb4_sprite_index(g, name);
            load_ok = idx >= 0 &&
                      load_sprite_pixels(g, &g->sprites[idx]) == 0;
        }
        load_screen_next = 0;
        if (load_ok) {
        Rb4Sprite *sp = &g->sprites[idx];
        if (sp->w == RB4_FB_W && sp->h == RB4_FB_H) {
            sp->scaled = sp->px;
            sp->px = NULL;
            sp->scaled_w = RB4_FB_W;
            sp->scaled_h = RB4_FB_H;
        }
        g->selector_world_loaded = g->selector_world;
        g->selector_lang_loaded = lang;
    } else {
        progress(g, "seletor-faltou", g->selector_world, RB4_WORLD_COUNT);
        g->selector_world_loaded = -2 - g->selector_world;
        g->selector_lang_loaded = lang;
        }
    }
    progress(g, "seletor-pronto", g->selector_world, RB4_WORLD_COUNT);
}

/* Desenha um placement pelo cache (centro em coordenadas de tela
 * logicas). Sem cache, cai no blit rotacionado direto.
 * v162: no-tree-vectorize obrigatorio, mesmo defeito de
 * draw_cache_spans (aqui os registradores lidos sem escrita
 * sao v26-v31): blend kind2 virava preto apos 8 px. */
#if defined(__GNUC__)
__attribute__((optimize("no-tree-vectorize")))
#endif
static void draw_placement_clip(Rb4Game *g, const Rb4Placement *pl,
                                float screen_cx, float screen_cy,
                                int clip_x0, int clip_x1)
{
    int dx, dy, i;
    if (!pl->cache || !pl->spans) {
        if (pl->sprite < 0 || pl->sprite >= g->sprite_count)
            return;
        if (pl->rot_deg > -0.01f && pl->rot_deg < 0.01f)
            blit(g, &g->sprites[pl->sprite],
                 screen_cx - pl->w * 0.5f, screen_cy - pl->h * 0.5f,
                 pl->w, pl->h);
        else
            blit_rot(g, &g->sprites[pl->sprite], screen_cx, screen_cy,
                     pl->w, pl->h, pl->rot_deg);
        return;
    }
    dx = (int)floorf((screen_cx + pl->cache_ox) * RB4_FB_SCALE + 0.5f);
    dy = (int)floorf((screen_cy + pl->cache_oy) * RB4_FB_SCALE + 0.5f);
    if (dx + pl->cache_w <= clip_x0 || dx >= clip_x1)
        return; /* v105: fora do clip, sem varrer spans */
    if (dx + pl->cache_w <= 0 || dx >= rb4_view_clip_x1 ||
        dy + pl->cache_h + 16 <= 0 || dy - 16 >= rb4_view_clip_y1)
        return;
    if (pl->is_bridge && g->bridge_y != 0.0f) {
        /* Deformacao continua por coluna (shear inverso): cada coluna
         * de destino amostra a coluna fonte deslocada pela deflexao
         * senoidal naquele x. Sem fatias verticais: as fatias de 18 px
         * da v3 abriam frestas/descontinuidades entre fatias vizinhas
         * (riscos claros na ponte relatados pelo Lucas). Aqui o
         * deslocamento varia no maximo ~0,13 px por coluna, entao o
         * contorno e continuo e nenhum pixel do fundo vaza entre
         * colunas. Custo: bbox da ponte (~360x90), desprezivel. */
        int x, y;
        int x0 = dx < 0 ? 0 : dx;
        int x1 = dx + pl->cache_w > rb4_view_clip_x1
                     ? rb4_view_clip_x1 : dx + pl->cache_w;
        if (x1 > clip_x1) x1 = clip_x1;
        for (x = x0; x < x1; x++) {
            float world_x = g->cam_x + (float)x / RB4_FB_SCALE;
            int off = (int)floorf(rb4_bridge_deflection(g, world_x) *
                                  RB4_FB_SCALE + 0.5f);
            int sx = x - dx;
            int y0 = dy + off;
            int yy0 = y0 < 0 ? 0 : y0;
            int yy1 = y0 + pl->cache_h > rb4_view_clip_y1
                          ? rb4_view_clip_y1 : y0 + pl->cache_h;
            for (y = yy0; y < yy1; y++) {
                uint32_t px = pl->cache[(size_t)(y - y0) *
                                        (size_t)pl->cache_w + sx];
                unsigned int a = px >> 24;
                if (a == 0) continue;
                if (a == 255)
                    g->fb[(size_t)y * RB4_FB_W + x] = px;
                else
                    g->fb[(size_t)y * RB4_FB_W + x] =
                        blend_px(g->fb[(size_t)y * RB4_FB_W + x], px);
            }
        }
        return;
    }
    if (dx + pl->cache_w <= 0 || dx >= rb4_view_clip_x1 ||
        dy + pl->cache_h <= 0 || dy >= rb4_view_clip_y1)
        return;
    /* v36: spans sao ordenados por linha; pula direto para a
     * primeira linha visivel (arte colada tem 738 linhas, a tela
     * mostra 720 e o resto era varrido a toa todo quadro) e para
     * na ultima. */
    {
        int lo = 0, hi = pl->span_count, first_y = -dy;
        while (lo < hi) {
            int mid = (lo + hi) / 2;
            if (pl->spans[mid].y < first_y) lo = mid + 1;
            else hi = mid;
        }
        i = lo;
    }
    for (; i < pl->span_count; i++) {
        const Rb4Span *sn = &pl->spans[i];
        const uint32_t *srow;
        int y, x0, x1;
        uint32_t *drow;
        if (sn->kind == 0) continue;
        srow = pl->cache + sn->y * pl->cache_w;
        y = dy + sn->y;
        if (y >= rb4_view_clip_y1) break; /* spans ordenados */
        if (y < 0) continue;
        x0 = dx + sn->x0;
        x1 = dx + sn->x1;
        if (x1 <= 0 || x0 >= rb4_view_clip_x1) continue;
        drow = g->fb + y * RB4_FB_W;
        if (x0 < clip_x0) x0 = clip_x0;
        if (x1 > clip_x1) x1 = clip_x1;
        if (x0 < 0) x0 = 0;
        if (x1 > rb4_view_clip_x1) x1 = rb4_view_clip_x1;
        if (x1 <= x0) continue;
        if (sn->kind == 1) {
            /* v36: a proxima linha da arte larga (stride ~14 KB)
             * entra no cache enquanto esta e copiada. */
            __builtin_prefetch(srow + pl->cache_w + (x0 - dx), 0, 0);
            span_copy_px(drow + x0, srow + (x0 - dx), x1 - x0);
        } else {
            int x;
            for (x = x0; x < x1; x++)
                drow[x] = blend_px2(drow[x], srow[x - dx]);
        }
    }
}

static void draw_water_extension(Rb4Game *g, const Rb4Placement *pl,
                                 float screen_cx, float screen_cy,
                                 int clip_x0, int clip_x1)
{
    int dx = (int)floorf(screen_cx + pl->cache_ox + 0.5f);
    int dy = (int)floorf(screen_cy + pl->cache_oy + 0.5f);
    int row;
    for (row = 18; row < 46 && row < pl->cache_h; row++) {
        int y = dy + row - 24, x;
        int x0 = dx < clip_x0 ? clip_x0 - dx : 0;
        int x1 = pl->cache_w;
        const uint32_t *srow;
        uint32_t *drow;
        if (dx + x1 > clip_x1) x1 = clip_x1 - dx;
        if (dx + x1 > rb4_view_clip_x1)
            x1 = rb4_view_clip_x1 - dx;
        if (y < 0 || y >= rb4_view_clip_y1 || x1 <= x0)
            continue;
        srow = pl->cache + row * pl->cache_w;
        drow = g->fb + y * RB4_FB_W + dx;
        for (x = x0; x < x1; x++) {
            uint32_t px = srow[x];
            unsigned int a = px >> 24;
            if (!a)
                continue;
            /* v206: opaco direto -- blend_px(d,px) com
             * alfa 255 ja e px, e o segundo blend tambem;
             * pixel identico sem as duas chamadas. */
            drow[x] = a == 255 ? px
                               : blend_px(blend_px(drow[x], px),
                                          px);
        }
    }
}

static void draw_placement(Rb4Game *g, const Rb4Placement *pl,
                           float screen_cx, float screen_cy)
{
    /* v82 (mundo 2): a faixa de grama/terra e continua sobre o
     * poco e a agua nascia abaixo dela (retangulo azul
     * subterraneo). Estende a superficie da agua ate o nivel da
     * grama, sem asset novo: o poco passa a ler como poco.
     * v143: a extensao acompanha os tiles do repeatX, clipada
     * a largura total; antes so o tile central a recebia e
     * virava faixa ciano sobre a grama (fases 17-25). */
    int agua = g->level.world == 2 && pl->sprite >= 0 &&
        pl->sprite < g->sprite_count && pl->cache &&
        g->sprites[pl->sprite].is_water; /* v206: sem strstr/frame */
    /* v98: sem halo inventado na chave (original nao tem). */
    if (pl->repeat_x > 0.0f && pl->rot_deg == 0.0f && pl->cache) {
        float left = screen_cx - pl->w * 0.5f;
        float tile = pl->repeat_x < pl->w ? pl->repeat_x : pl->w;
        float x;
        int clip0 = (int)floorf(left * RB4_FB_SCALE);
        int clip1 = (int)ceilf((left + pl->w) * RB4_FB_SCALE);
        for (x = left; x < left + pl->w - 0.5f; x += tile) {
            if (x + tile <= 0.0f || x >= (float)RB4_SCREEN_W)
                continue;
            if (agua)
                draw_water_extension(g, pl, x + tile * 0.5f,
                                     screen_cy, clip0, clip1);
            draw_placement_clip(g, pl, x + tile * 0.5f, screen_cy,
                                clip0, clip1);
        }
        return;
    }
    if (agua)
        draw_water_extension(g, pl, screen_cx, screen_cy,
                             0, RB4_FB_W);
    draw_placement_clip(g, pl, screen_cx, screen_cy, 0, RB4_FB_W);
}

/* v84: fonte arredondada original (Shark Soft Bites dos dados
 * originais), rasterizada em rb4_fonte.inc. A bitmap 5x7 pixel
 * divergia de todos os textos do original (titulo NIVEL, FIM DE
 * JOGO, dicas). scale mantem o significado antigo (altura ~9*scale). */
#include "rb4_fonte.inc"

static const Rb4Glyph *glyph_for(char c)
{
    int i;
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    for (i = 0; i < RB4_GLYPH_COUNT; i++)
        if (rb4_glyphs[i].c == c) return &rb4_glyphs[i];
    return NULL;
}

static int text_width(const char *s, int scale)
{
    float f = (float)scale / 7.0f, w = 0.0f;
    int i;
    for (i = 0; s[i]; i++) {
        const Rb4Glyph *gl;
        if (((unsigned char)s[i] == 0xC3 ||
             (unsigned char)s[i] == 0xC2) && s[i + 1]) i++;
        else if (((unsigned char)s[i] & 0xC0) == 0x80) continue;
        if (s[i] == ' ') { w += 18.0f * f; continue; } /* v125: mesmo avanco do desenho; credito centrado de verdade */
        gl = glyph_for(s[i]);
        w += (gl ? (float)gl->adv : 26.0f) * f;
    }
    return (int)(w + 0.5f);
}

static void text_rect(Rb4Game *g, int x, int y, int w, int h,
                      uint32_t color, int alpha)
{
    if (alpha >= 255) fill_rect(g, x, y, w, h, color);
    else if (alpha > 0) blend_rect(g, x, y, w, h, color, alpha);
}

static void draw_text_alpha(Rb4Game *g, int x, int y, const char *s,
                            int scale, uint32_t color, int alpha)
{
    float f = (float)scale / 7.0f, pen = (float)x;
    int i;
    if (alpha <= 0) return;
    for (i = 0; s[i]; i++) {
        char c = s[i];
        int accent = 0, gx, gy, invert = 0;
        const Rb4Glyph *gl;
        if ((unsigned char)c == 0xC2 && s[i + 1]) {
            /* v225: ES "¡PRONTO!" -- 0xC2 0xA1 e o '!'
             * invertido; antes virava dois espacos. */
            unsigned char d = (unsigned char)s[++i];
            if (d == 0xA1) { c = '!'; invert = 1; }
            else c = '?';
        } else if ((unsigned char)c == 0xC3 && s[i + 1]) {
            unsigned char d = (unsigned char)s[++i];
            switch (d) {
            case 0x83: case 0xA3: c = 'A'; accent = 1; break;
            case 0x87: case 0xA7: c = 'C'; accent = 2; break;
            case 0x89: case 0xA9: c = 'E'; accent = 3; break;
            case 0x8D: case 0xAD: c = 'I'; accent = 3; break;
            case 0x9A: case 0xBA: c = 'U'; accent = 3; break;
            case 0x93: case 0xB3: c = 'O'; accent = 3; break;
            case 0x91: case 0xB1: c = 'N'; accent = 1; break;
            case 0x82: case 0xA2: c = 'A'; accent = 4; break;
            case 0x8A: case 0xAA: c = 'E'; accent = 4; break;
            case 0x94: case 0xB4: c = 'O'; accent = 4; break;
            default: c = '?'; break;
            }
        }
        if (c == ' ') { pen += 18.0f * f; continue; }
        gl = glyph_for(c);
        if (!gl) { pen += 26.0f * f; continue; }
        {
            int dw = (int)((float)gl->w * f + 0.5f);
            int dh = (int)((float)gl->h * f + 0.5f);
            int x0 = (int)(pen + (float)gl->ox * f);
            int y0 = y + (int)((float)gl->oy * f);
            uint32_t rgb = color & 0x00FFFFFFu;
            if (dw < 1) dw = 1;
            if (dh < 1) dh = 1;
            for (gy = 0; gy < dh; gy++) {
                int sy = (invert ? (dh - 1 - gy) : gy) *
                         gl->h / dh;
                int yy = y0 + gy;
                if (yy < 0 || yy >= rb4_view_clip_y1) continue;
                for (gx = 0; gx < dw; gx++) {
                    int sx = gx * gl->w / dw;
                    int idx = sy * gl->w + sx;
                    unsigned int a4 = (idx & 1)
                        ? (gl->bits[idx >> 1] & 0x0F)
                        : (gl->bits[idx >> 1] >> 4);
                    int xx = x0 + gx;
                    unsigned int a;
                    if (!a4 || xx < 0 || xx >= rb4_view_clip_x1)
                        continue;
                    a = a4 * 17u * (unsigned int)alpha / 255u;
                    if (a >= 250u)
                        g->fb[(size_t)yy * RB4_FB_W + xx] =
                            0xFF000000u | rgb;
                    else if (a)
                        g->fb[(size_t)yy * RB4_FB_W + xx] = blend_px(
                            g->fb[(size_t)yy * RB4_FB_W + xx],
                            (a << 24) | rgb);
                }
            }
            /* Acentos sobre a letra arredondada. */
            {
                int cx = x0 + dw / 2, th = scale > 2 ? scale : 2;
                if (accent == 1)
                    text_rect(g, cx - th, y - th * 2, th * 2, th,
                              color, alpha);
                else if (accent == 2)
                    text_rect(g, cx - th / 2, y0 + dh, th, th * 2,
                              color, alpha);
                else if (accent == 3)
                    text_rect(g, cx + th / 2, y - th * 2, th, th,
                              color, alpha);
                else if (accent == 4) {
                    text_rect(g, cx - th, y - th, th, th, color, alpha);
                    text_rect(g, cx, y - th, th, th, color, alpha);
                }
            }
        }
        pen += (float)gl->adv * f;
    }
}


static void draw_text_centered_alpha(Rb4Game *g, int cx, int y,
                                     const char *s, int scale,
                                     uint32_t color, int alpha)
{
    draw_text_alpha(g, cx - text_width(s, scale) / 2 + 2, y + 2, s,
                    scale, 0xFF402010u, alpha);
    draw_text_alpha(g, cx - text_width(s, scale) / 2, y, s, scale,
                    color, alpha);
}
static void draw_text_centered(Rb4Game *g, int cx, int y, const char *s,
                               int scale, uint32_t color)
{
    draw_text_centered_alpha(g, cx, y, s, scale, color, 255);
}

/* v80 (Lucas, video de referencia): o anel de selecao e SEMPRE
 * branco; quem fica verde ao confirmar e o icone/botao vermelho
 * escolhido, por ~0,25 s. */
static uint32_t selection_color(const Rb4Game *g)
{
    (void)g;
    return 0xFFFFFFFFu;
}

/* Recolore os pixels vermelhos dentro da elipse para verde,
 * preservando o sombreado (brilho vira verde claro, borda escura
 * vira verde escuro, icone branco continua branco). */
static void greenify_ellipse(Rb4Game *g, float cx, float cy,
                             float rx, float ry)
{
    int x0 = (int)(cx - rx), x1 = (int)(cx + rx);
    int y0 = (int)(cy - ry), y1 = (int)(cy + ry);
    int x, y;
    if (g->confirm_flash_t <= 0.0f || (int)g->state != g->confirm_state) return; /* v114 sem vazar p/ outra tela */
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > RB4_FB_W) x1 = RB4_FB_W;
    if (y1 > RB4_FB_H) y1 = RB4_FB_H;
    for (y = y0; y < y1; y++) {
        float dy = ((float)y - cy) / ry;
        uint32_t *row = g->fb + y * RB4_FB_W;
        for (x = x0; x < x1; x++) {
            float dx = ((float)x - cx) / rx;
            uint32_t px;
            int r, gg, b;
            if (dx * dx + dy * dy > 1.0f) continue;
            px = row[x];
            r = (int)((px >> 16) & 0xFFu);
            gg = (int)((px >> 8) & 0xFFu);
            b = (int)(px & 0xFFu);
            if (r > 90 && r > gg + 35 && r > b + 35)
                row[x] = (px & 0xFF000000u) |
                         ((uint32_t)(gg / 2) << 16) |
                         ((uint32_t)r << 8) |
                         (uint32_t)(b / 2);
            else if (r < 95 && gg < 95 && b < 95 &&
                     r - gg < 35 && gg - r < 35 &&
                     gg - b < 35 && b - gg < 35) {
                /* v102: bola preta/futebol (neutro escuro) tambem
                 * fica verde ao confirmar, por luminancia. */
                int lum = (r + gg + b) / 3;
                row[x] = (px & 0xFF000000u) |
                         ((uint32_t)(lum / 2) << 16) |
                         ((uint32_t)(80 + lum) << 8) |
                         (uint32_t)(lum / 2);
            } else if (b > 70 && b > gg + 30 && r > gg + 20)
                /* v101: amora roxa vira verde (troca dominante) */
                row[x] = (px & 0xFF000000u) |
                         ((uint32_t)(r / 2) << 16) |
                         ((uint32_t)b << 8) |
                         (uint32_t)(gg / 2);
        }
    }
}

static void draw_ellipse_ring(Rb4Game *g, float cx, float cy,
                              float rx, float ry, uint32_t color)
{
    int i;
    for (i = 0; i < 360; i += 2) {
        float rad = (float)i * (float)M_PI / 180.0f;
        int x = (int)(cx + cosf(rad) * rx);
        int y = (int)(cy + sinf(rad) * ry);
        fill_rect(g, x - 3, y - 3, 7, 7, color);
    }
}

/* Telas de fundo por idioma (assets gerados por
 * tools/gerar_idiomas.py); se a variante faltar, cai na PT. */
static const char *const menu_screens[RB4_LANG_COUNT] = {
    "rb4-menu-screen", "rb4-menu-screen-es", "rb4-menu-screen-en"
};
static const char *const pers_screens[RB4_LANG_COUNT] = {
    "rb4-tela-personagens", "rb4-tela-personagens-es",
    "rb4-tela-personagens-en"
};
static const char *const cfg_screens[RB4_LANG_COUNT] = {
    "rb4-tela-config", "rb4-tela-config-es", "rb4-tela-config-en"
};

static int lang_of(const Rb4Game *g)
{
    return (g->language >= 0 && g->language < RB4_LANG_COUNT)
               ? g->language : RB4_LANG_PT;
}

/* Credito do criador (pedido do Lucas, v75): "LUSKINGBR" discreto
 * SOMENTE em Configuracoes (nao no menu inicial, nem seletor,
 * nem HUD), fonte do jogo, base y=704, centralizado na tela
 * (v120, pedido do Lucas). Igual nos 3 idiomas. */
static void draw_credit(Rb4Game *g)
{
    int idx = rb4_sprite_index(g, "rb4-credito-luskingbr");
    if (idx >= 0 && g->sprites[idx].px) { /* v124 */
        const Rb4Sprite *sp = &g->sprites[idx];
        /* v118 (Lucas): "Port criado por LUSKINGBR". */
        const char *pre = "Port criado por";
        int pw = text_width(pre, 4);
        int total = pw + 14 + sp->w;
        int px = (RB4_SCREEN_W - total) / 2 + 2; /* v126: bbox do sprite */
        draw_text_alpha(g, px + 2, 668, pre, 4, 0xFF402010u, 255);
        draw_text_alpha(g, px, 666, pre, 4, 0xFFFFFFFFu, 255);
        blit(g, sp, (float)(px + pw + 14),
             704.0f - (float)sp->h, (float)sp->w, (float)sp->h);
    } else {
        /* v123: sem o sprite, o credito nao some. */
        draw_text_centered(g, RB4_SCREEN_W / 2, 666,
                           "Port criado por LUSKINGBR", 4,
                           0xFFFFFFFFu);
    }
}

/* v169: blit de recorte do atlas da abertura, com alfa global
 * (fade dos botoes) e rotacao opcional (quadrado entrando).
 * Amostragem 1:1 (recortes ja no tamanho final do menu).
 * v175: Lucas relatou a animacao travando no console. Causa:
 * o blit generico fazia, por pixel da caixa delimitadora
 * (+40 px de margem em cada lado, ~900 mil iteracoes/quadro
 * no pico), 4 multiplicacoes float e 2 chamadas de floorf
 * (biblioteca no PPC, nao instrucao -- conferido no ELF da
 * v174), mesmo p/ camadas sem rotacao e pixels transparentes
 * ou fora do recorte. Agora: sem rotacao, caminho inteiro
 * 1:1 sem float por pixel; alfa global via LUT de 256 (sem
 * divisao por pixel); blend empacotado blend_px2 (exato,
 * mesmo arredondamento); rotacao so do quadrado, em ponto
 * incremental (sem floorf por pixel) e caixa justa. Amostragem e visual
 * identicos (quadro final pixel a pixel, test_v174/v175). */
static void abertura_registra(int x0, int y0, int x1, int y1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > RB4_FB_W) x1 = RB4_FB_W;
    if (y1 > RB4_FB_H) y1 = RB4_FB_H;
    if (x1 <= x0 || y1 <= y0) return;
    if (abertura_cur_n >= 6) return;
    abertura_cur[abertura_cur_n][0] = x0;
    abertura_cur[abertura_cur_n][1] = y0;
    abertura_cur[abertura_cur_n][2] = x1;
    abertura_cur[abertura_cur_n][3] = y1;
    abertura_cur_n++;
}

__attribute__((optimize("no-tree-vectorize")))
static void abertura_blit(Rb4Game *g, int sx, int sy, int sw, int sh,
                          float dx, float dy, int alpha, float rot_deg)
{
    unsigned char lut[256];
    int i;
    if (!abertura_atlas || alpha <= 0) return;
    if (alpha > 255) alpha = 255;
    if (alpha < 255)
        for (i = 0; i < 256; i++)
            lut[i] = (unsigned char)(i * alpha / 255);
    if (rot_deg == 0.0f) {
        /* Destino x cobre ix=floor(x-dx) em [0,sw): x em
         * [ceil(dx), ceil(dx+sw)) e ix = x - ceil(dx) antes do
         * clip. Idem y. Sem float no loop interno. */
        int x0 = (int)ceilf(dx), x1 = (int)ceilf(dx + (float)sw);
        int y0 = (int)ceilf(dy), y1 = (int)ceilf(dy + (float)sh);
        int ix0 = 0, iy0 = 0, x, y;
        abertura_registra(x0, y0, x1, y1);
        if (x0 < 0) { ix0 = -x0; x0 = 0; }
        if (y0 < 0) { iy0 = -y0; y0 = 0; }
        if (x1 > RB4_FB_W) x1 = RB4_FB_W;
        if (y1 > RB4_FB_H) y1 = RB4_FB_H;
        for (y = y0; y < y1; y++) {
            const uint32_t *src = abertura_atlas +
                (size_t)(sy + iy0 + (y - y0)) *
                    RB4_ABERTURA_ATLAS_W + (sx + ix0);
            uint32_t *dst = g->fb + (size_t)y * RB4_FB_W + x0;
            int n = x1 - x0;
            if (alpha == 255) {
                for (x = 0; x < n; x++) {
                    uint32_t s = src[x];
                    unsigned int a = s >> 24;
                    if (a == 255) dst[x] = s;
                    else if (a) dst[x] = blend_px2(dst[x], s);
                }
            } else {
                for (x = 0; x < n; x++) {
                    uint32_t s = src[x];
                    unsigned int a = lut[s >> 24];
                    if (a)
                        dst[x] = blend_px2(dst[x],
                            (a << 24) | (s & 0x00FFFFFFu));
                }
            }
        }
        return;
    }
    {
        float cx = dx + sw * 0.5f, cy = dy + sh * 0.5f;
        float rad = rot_deg * (float)M_PI / 180.0f;
        float cs = cosf(rad), sn = sinf(rad);
        float ex = (fabsf(cs) * (float)sw +
                    fabsf(sn) * (float)sh) * 0.5f;
        float ey = (fabsf(sn) * (float)sw +
                    fabsf(cs) * (float)sh) * 0.5f;
        int x0 = (int)floorf(cx - ex) - 1;
        int x1 = (int)ceilf(cx + ex) + 1;
        int y0 = (int)floorf(cy - ey) - 1;
        int y1 = (int)ceilf(cy + ey) + 1;
        int x, y;
        abertura_registra(x0, y0, x1, y1);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > RB4_FB_W) x1 = RB4_FB_W;
        if (y1 > RB4_FB_H) y1 = RB4_FB_H;
        for (y = y0; y < y1; y++) {
            float rx = (float)x0 - cx, ry = (float)y - cy;
            float lx = rx * cs + ry * sn + sw * 0.5f;
            float ly = -rx * sn + ry * cs + sh * 0.5f;
            uint32_t *row = g->fb + (size_t)y * RB4_FB_W;
            for (x = x0; x < x1; x++) {
                if (lx >= 0.0f && ly >= 0.0f) {
                    int ix = (int)lx, iy = (int)ly;
                    if (ix < sw && iy < sh) {
                        uint32_t s = abertura_atlas[
                            (size_t)(sy + iy) *
                                RB4_ABERTURA_ATLAS_W + (sx + ix)];
                        unsigned int a = alpha == 255
                            ? (s >> 24) : lut[s >> 24];
                        if (a == 255) row[x] = s;
                        else if (a)
                            row[x] = blend_px2(row[x],
                                (a << 24) | (s & 0x00FFFFFFu));
                    }
                }
                lx += cs;
                ly -= sn;
            }
        }
    }
}

static float abertura_ease(float p, int tipo)
{
    if (p < 0.0f) p = 0.0f;
    if (p > 1.0f) p = 1.0f;
    if (tipo == 0) return p * p;              /* cai acelerando */
    if (tipo == 1) return 1.0f - (1.0f - p) * (1.0f - p);
    return p * p * (3.0f - 2.0f * p);         /* assenta suave */
}

/* v169: abertura em camadas sobre o cenario vazio. Anel de
 * selecao so aparece com o menu final. v174: a imagem assada
 * do menu e o quadro final desta abertura (sprites inteiros
 * originais); antes ela tinha os personagens esticados na
 * vertical e eles "achatavam" ao fim da animacao (Lucas). */
static int render_menu_abertura(Rb4Game *g)
{
    float t = g->menu_intro_t;
    int i, y;
    if (!abertura_fundo || !abertura_atlas) return 0;
    /* v175: restaura so os retangulos do quadro anterior
     * (memcpy de tela cheia custava 8,22 ms/quadro no
     * console). Primeiro quadro ou relogio p/ tras: tela
     * inteira, como antes. */
    if (!abertura_frame_started || t < abertura_last_t) {
        memcpy(g->fb, abertura_fundo,
               (size_t)RB4_FB_W * RB4_FB_H * sizeof(uint32_t));
    } else {
        for (i = 0; i < abertura_dirty_n; i++) {
            int x0 = abertura_dirty[i][0];
            int y0 = abertura_dirty[i][1];
            int x1 = abertura_dirty[i][2];
            int y1 = abertura_dirty[i][3];
            for (y = y0; y < y1; y++)
                memcpy(g->fb + (size_t)y * RB4_FB_W + x0,
                       abertura_fundo + (size_t)y * RB4_FB_W + x0,
                       (size_t)(x1 - x0) * sizeof(uint32_t));
        }
    }
    abertura_frame_started = 1;
    abertura_last_t = t;
    abertura_cur_n = 0;
    /* Titulo: cai (0,15-0,44), quica p/ cima (0,44-0,67,
     * topo corta), desce e assenta (0,67-0,97). */
    if (t >= 0.15f) {
        float dy;
        if (t < 0.44f)
            dy = -260.0f + 276.0f *
                 abertura_ease((t - 0.15f) / 0.29f, 0);
        else if (t < 0.67f)
            dy = 16.0f - 88.0f *
                 abertura_ease((t - 0.44f) / 0.23f, 1);
        else
            dy = -72.0f + 72.0f *
                 abertura_ease((t - 0.67f) / 0.30f, 2);
        abertura_blit(g, 0, 417, 720, 205, 275.0f, 55.0f + dy,
                      255, 0.0f);
    }
    /* Bolinha pela esquerda, quadrado pela direita com
     * overshoot p/ dentro/cima (1,13-1,39), recuam e
     * assentam nos cantos (1,39-1,72); quadrado gira. */
    if (t >= 1.13f) {
        float p, dxr, dxb, dy, rot;
        if (t < 1.39f) {
            p = abertura_ease((t - 1.13f) / 0.26f, 1);
            dxr = -350.0f + 405.0f * p;
            dxb = 290.0f - 345.0f * p;
            dy = -28.0f * p;
            rot = -7.0f * p;
        } else {
            p = abertura_ease((t - 1.39f) / 0.33f, 2);
            dxr = 55.0f * (1.0f - p);
            dxb = -55.0f * (1.0f - p);
            dy = -28.0f * (1.0f - p);
            rot = -7.0f * (1.0f - p);
        }
        /* v173: sprites inteiros originais (antes recortes
         * da imagem assada, cortados nas bordas da tela --
         * a borda reta aparecia na entrada). Destinos
         * finais ajustados contra a imagem assada. */
        abertura_blit(g, 0, 0, 421, 417, -106.0f + dxr,
                      337.0f + dy, 255, 0.0f); /* bolinha */
        abertura_blit(g, 421, 0, 347, 416, 1000.0f + dxb,
                      354.0f + dy, 255, rot);  /* quadrado */
    }
    /* So os 3 botoes atuais do menu, em fade (1,46-1,72),
     * junto do assentamento. Nada de sociais/selo/logo. */
    if (t >= 1.46f) {
        int alpha = (int)(255.0f *
                          abertura_ease((t - 1.46f) / 0.26f, 2));
        abertura_blit(g, 768, 0, 250, 200, 320.0f, 340.0f,
                      alpha, 0.0f);            /* Personagens */
        abertura_blit(g, 720, 417, 210, 245, 535.0f, 310.0f,
                      alpha, 0.0f);            /* Inicio */
        abertura_blit(g, 1018, 0, 250, 200, 710.0f, 340.0f,
                      alpha, 0.0f);            /* Configuracoes */
    }
    memcpy(abertura_dirty, abertura_cur, sizeof(abertura_cur));
    abertura_dirty_n = abertura_cur_n;
    return 1;
}

static void render_menu(Rb4Game *g)
{
    int idx = rb4_sprite_index(g, menu_screens[lang_of(g)]);
    /* Centros/raios medidos por segmentacao na referencia e mapeados
     * para o menu recomposto 1280x720 (tools/gerar_menu.py). Os valores
     * antigos (385/895, y=430) deixavam o anel fora do botao. As
     * variantes ES/EN redesenham so os rotulos, nos mesmos centros. */
    static const float btn_x[3] = { 434.0f, 640.0f, 845.0f };
    static const float btn_y[3] = { 400.0f, 392.0f, 400.0f };
    static const float btn_rx[3] = { 42.0f, 67.0f, 42.0f };
    static const float btn_ry[3] = { 46.0f, 66.0f, 46.0f };
    /* v169: abertura do boot em camadas (sem anel/verde). */
    if (g->menu_intro_active && render_menu_abertura(g))
        return;
    if (idx < 0) idx = rb4_sprite_index(g, menu_screens[RB4_LANG_PT]);
    /* v130: copia parcial -- tela do idioma existe no manifesto
     * mas sem pixels: cai p/ PT como Personagens/Config, em vez
     * de menu so com ceu azul e anel. */
    if (idx >= 0 && !g->sprites[idx].scaled && !g->sprites[idx].px) {
        int pt = rb4_sprite_index(g, menu_screens[RB4_LANG_PT]);
        if (pt >= 0 && (g->sprites[pt].scaled || g->sprites[pt].px))
            idx = pt;
    }
    if (idx >= 0 && g->sprites[idx].scaled)
        memcpy(g->fb, g->sprites[idx].scaled,
               (size_t)RB4_FB_W * RB4_FB_H * sizeof(uint32_t));
    else if (idx >= 0 && g->sprites[idx].px)
        blit(g, &g->sprites[idx], 0.0f, 0.0f,
             (float)RB4_SCREEN_W, (float)RB4_SCREEN_H);
    else
        fill_rect(g, 0, 0, RB4_SCREEN_W, RB4_SCREEN_H, 0xFF7ED6F2u);
    /* Botao vermelho vira verde ao confirmar; anel branco. */
    greenify_ellipse(g, btn_x[g->menu_sel], btn_y[g->menu_sel],
                     btn_rx[g->menu_sel] + 4.0f,
                     btn_ry[g->menu_sel] + 4.0f);
    draw_ellipse_ring(g, btn_x[g->menu_sel], btn_y[g->menu_sel],
                      btn_rx[g->menu_sel] + 9.0f, btn_ry[g->menu_sel] + 9.0f,
                      selection_color(g));
    draw_ellipse_ring(g, btn_x[g->menu_sel], btn_y[g->menu_sel],
                      btn_rx[g->menu_sel] + 16.0f,
                      btn_ry[g->menu_sel] + 16.0f, selection_color(g));
}

/* v122 (reaplicado da v83, perdido na volta a base v80): o fill
 * de tela cheia do fundo era desperdicio onde os spans opacos ja
 * cobrem tudo. Preenche so os buracos: complemento, por linha,
 * da uniao dos spans OPACOS das camadas de fundo. Pixel
 * identico: onde ha span opaco o fill era sobrescrito; onde ha
 * alfa sem base opaca, o buraco recebe o fill e o alfa mistura
 * sobre ele, como antes. Sem cache/overflow: fill cheio. */
typedef struct {
    const Rb4Span *spans;
    int span_count, dx, dy;
} Rb4BgCover;
#define RB4_BG_MAX_LAYERS 8
#define RB4_BG_MAX_INTERVALS 24
static int fill_bg_holes(Rb4Game *g, uint32_t color,
                         const Rb4BgCover *layers, int nlayers)
{
    static short iv[RB4_FB_H][RB4_BG_MAX_INTERVALS][2];
    static unsigned char ivn[RB4_FB_H];
    int li, i, y;
    memset(ivn, 0, sizeof(ivn));
    for (li = 0; li < nlayers; li++) {
        const Rb4BgCover *L = &layers[li];
        if (!L->spans) return 0;
        for (i = 0; i < L->span_count; i++) {
            const Rb4Span *sn = &L->spans[i];
            int yy, x0, x1;
            if (sn->kind != 1) continue;
            yy = L->dy + sn->y;
            if (yy < 0 || yy >= rb4_view_clip_y1) continue;
            x0 = L->dx + sn->x0;
            x1 = L->dx + sn->x1;
            if (x0 < 0) x0 = 0;
            if (x1 > rb4_view_clip_x1) x1 = rb4_view_clip_x1;
            if (x1 <= x0) continue;
            if (ivn[yy] >= RB4_BG_MAX_INTERVALS) return 0;
            iv[yy][ivn[yy]][0] = (short)x0;
            iv[yy][ivn[yy]][1] = (short)x1;
            ivn[yy]++;
        }
    }
    for (y = 0; y < rb4_view_clip_y1; y++) {
        int n = ivn[y], a, b, cur = 0;
        for (a = 1; a < n; a++) {
            short x0 = iv[y][a][0], x1 = iv[y][a][1];
            for (b = a - 1; b >= 0 && iv[y][b][0] > x0; b--) {
                iv[y][b + 1][0] = iv[y][b][0];
                iv[y][b + 1][1] = iv[y][b][1];
            }
            iv[y][b + 1][0] = x0;
            iv[y][b + 1][1] = x1;
        }
        for (a = 0; a < n; a++) {
            if (iv[y][a][0] > cur)
                fill_rect(g, cur, y, iv[y][a][0] - cur, 1, color);
            if (iv[y][a][1] > cur) cur = iv[y][a][1];
            if (cur >= rb4_view_clip_x1) break;
        }
        if (cur < rb4_view_clip_x1)
            fill_rect(g, cur, y, rb4_view_clip_x1 - cur, 1, color);
    }
    return 1;
}

static void render_background(Rb4Game *g)
{

    int i;
    /* v122: fundo em espaco de tela: com a camera deslocada do
     * zoom, usa a camera original e desloca o desenho pelo
     * recorte, igual ao crop da v121. */
    float cam_x = g->cam_x - (rb4_zoom_shift ? rb4_zoom_off_x : 0);
    float cam_y = g->cam_y - (rb4_zoom_shift ? rb4_zoom_off_y : 0);
    float off_x = rb4_zoom_shift ? (float)rb4_zoom_off_x : 0.0f;
    float off_y = rb4_zoom_shift ? (float)rb4_zoom_off_y : 0.0f;
    {
        Rb4BgCover layers[RB4_BG_MAX_LAYERS];
        int nl = 0, ok = 1;
        for (i = 0; i < g->level.placement_count && ok; i++) {
            Rb4Placement *pl = &g->level.placements[i];
            float sx, sy;
            if (pl->layer != 0) continue;
            if (!pl->cache || !pl->spans || pl->repeat_x > 0.0f ||
                pl->is_bridge || nl >= RB4_BG_MAX_LAYERS) {
                ok = 0;
                break;
            }
            sx = pl->cx - cam_x * (1.0f - g->level.parallax_factor);
            if (pl->w >= (float)RB4_SCREEN_W) {
                float lo = (float)RB4_SCREEN_W - pl->w * 0.5f;
                float hi = pl->w * 0.5f;
                if (sx < lo) sx = lo;
                if (sx > hi) sx = hi;
            }
            sy = pl->cy - cam_y * 0.15f;
            layers[nl].spans = pl->spans;
            layers[nl].span_count = pl->span_count;
            layers[nl].dx = (int)floorf((sx - off_x + pl->cache_ox) *
                                        RB4_FB_SCALE + 0.5f);
            layers[nl].dy = (int)floorf((sy - off_y + pl->cache_oy) *
                                        RB4_FB_SCALE + 0.5f);
            nl++;
        }
        if (!ok || !fill_bg_holes(g, 0xFF8ED8F8u, layers, nl))
            fill_rect(g, 0, 0, RB4_SCREEN_W, RB4_SCREEN_H,
                      0xFF8ED8F8u);
    }
    for (i = 0; i < g->level.placement_count; i++) {
        Rb4Placement *pl = &g->level.placements[i];
        float sx, sy;
        if (pl->layer != 0) continue;
        sx = pl->cx - cam_x * (1.0f - g->level.parallax_factor);
        if (pl->w >= (float)RB4_SCREEN_W) {
            float lo = (float)RB4_SCREEN_W - pl->w * 0.5f;
            float hi = pl->w * 0.5f;
            if (sx < lo) sx = lo;
            if (sx > hi) sx = hi;
        }
        sy = pl->cy - cam_y * 0.15f;
        draw_placement(g, pl, sx - off_x, sy - off_y);
    }
}

/* v73: fundo em espaco de tela (background do JSON), parallax
 * diferencial e tile; nunca ancorado na fase. v75: escala 1,0
 * (tile repete a cada 960 px, parallax cam*parallax). */
static void draw_bg_layer(Rb4Game *g, int slot, int sprite,
                          float w, float h,
                          float parallax, int anchor, float voff)
{
    /* v81: camada unica cobrindo a tela (1440 px de largura),
     * parallax limitado a folga: o sol aparece uma vez so e
     * nao ha emenda/faixa vazia (auditoria v80). */
    Rb4Background *B = &g->level.background;
    const Rb4Sprite *sp = NULL;
    float scale = bg_cover_scale(B, w, h);
    float dw = w * scale, dh = h * scale;
    float off, x, y;
    /* v122: fundo de tela com camera original + deslocamento. */
    float cam_x = g->cam_x - (rb4_zoom_shift ? rb4_zoom_off_x : 0);
    float off_x = rb4_zoom_shift ? (float)rb4_zoom_off_x : 0.0f;
    float off_y = rb4_zoom_shift ? (float)rb4_zoom_off_y : 0.0f;
    if (dw <= 0.0f || dh <= 0.0f) return;
    if (sprite >= 0 && sprite < g->sprite_count)
        sp = &g->sprites[sprite];
    if (!B->cache[slot] && (!sp || !sp->px)) return;
    y = anchor == 1 ? (float)RB4_SCREEN_H - dh + voff : -voff;
    if (dh >= (float)RB4_SCREEN_H) y = 0.0f;
    y -= off_y;
    if (g->level.world == 4 || (slot == 2 && g->level.world >= 1 && g->level.world <= 3)) {
        /* v82: o "quadrado azul gigante" e o planeta do asset
         * original Back_04 (1024x512, proporcional a tela de
         * 960). O defeito era ficar fixo no centro: parallax
         * capado a folga de 160 px. Como no original (tile de
         * 960 com parallax 0,25), a camada rola e repete --
         * dw=1440 > tela, so um planeta visivel por vez. */
        float x2;
        off = fmodf(cam_x * parallax, dw);
        if (off < 0.0f) off += dw;
        for (x2 = -off - off_x; x2 < (float)rb4_view_clip_x1;
             x2 += dw) {
            if (B->cache[slot])
                draw_cache_spans(g, B->cache[slot], B->spans[slot],
                                 B->span_count[slot],
                                 B->cache_w[slot], B->cache_h[slot],
                                 (int)floorf(x2 + 0.5f),
                                 (int)floorf(y + 0.5f));
            else if (sp && sp->px)
                blit(g, sp, x2, y, dw, dh);
        }
        return;
    }
    off = cam_x * parallax * 0.35f;
    if (off < 0.0f) off = 0.0f;
    if (off > dw - (float)RB4_SCREEN_W)
        off = dw - (float)RB4_SCREEN_W;
    if (off < 0.0f) off = 0.0f;
    x = -off - off_x;
    if (B->cache[slot]) {
        draw_cache_spans(g, B->cache[slot], B->spans[slot],
                         B->span_count[slot], B->cache_w[slot],
                         B->cache_h[slot],
                         (int)floorf(x + 0.5f),
                         (int)floorf(y + 0.5f));
    } else if (sp && sp->px) {
        blit(g, sp, x, y, dw, dh);
    }
}
static void render_screen_background(Rb4Game *g)
{
    Rb4Background *B = &g->level.background;
    float cam_x = g->cam_x - (rb4_zoom_shift ? rb4_zoom_off_x : 0);
    float cam_y = g->cam_y - (rb4_zoom_shift ? rb4_zoom_off_y : 0);
    float off_x = rb4_zoom_shift ? (float)rb4_zoom_off_x : 0.0f;
    float off_y = rb4_zoom_shift ? (float)rb4_zoom_off_y : 0.0f;
    float voff = clampf(cam_y * 0.05f, 0.0f, 24.0f);
    /* v101/v102: fill pulado quando fundo opaco cobre a tela
     * (tile m5; camada back1 alta do m2 era overdraw puro). */
    /* v116: mundo 4: cache 1440x720 cobre a tela (back1_h
     * 480 falhava no teste); fill integral era overdraw.
     * So a faixa da costura alfa (colunas 1438-1439 do
     * cache) precisa do fill por baixo, senao ghosting. */
    if (g->level.world == 4 && B->cache[0] &&
        B->cache_w[0] >= RB4_SCREEN_W &&
        B->cache_h[0] >= RB4_SCREEN_H) {
        float dw = (float)B->cache_w[0];
        float off = fmodf(cam_x * B->back1_parallax, dw);
        int sx;
        if (off < 0.0f) off += dw;
        sx = (int)floorf(dw - 2.0f - off - off_x + 0.5f);
        if (sx > -2 && sx < RB4_SCREEN_W)
            fill_rect(g, sx, 0, 2, RB4_SCREEN_H,
                      0xFF000000u | B->fill);
        if (sx + (int)dw > -2 && sx + (int)dw < RB4_SCREEN_W)
            fill_rect(g, sx + (int)dw, 0, 2, RB4_SCREEN_H,
                      0xFF000000u | B->fill);
    } else if (!((B->tile_mode && B->cache[0]) ||
          (B->cache[0] && B->back1_h >= (float)RB4_SCREEN_H &&
           B->back1_anchor != 2)))
        fill_rect(g, 0, 0, RB4_SCREEN_W, RB4_SCREEN_H,
                  0xFF000000u | B->fill);
    if (B->tile_mode) {
        const Rb4Sprite *sp = NULL;
        float scale = 1.3333f; /* v81: tile m5 maior */
        float tw = B->tile_w * scale, th = B->tile_h * scale;
        float ox, oy, x, y;
        if (B->back1_sprite >= 0 &&
            B->back1_sprite < g->sprite_count)
            sp = &g->sprites[B->back1_sprite];
        if ((!B->cache[0] && (!sp || !sp->px)) ||
            tw <= 0.0f || th <= 0.0f) return;
        ox = fmodf(cam_x * B->back1_parallax * scale, tw);
        oy = fmodf(cam_y * B->back1_parallax * scale, th);
        if (ox < 0.0f) ox += tw;
        if (oy < 0.0f) oy += th;
        for (y = -oy - off_y; y < (float)rb4_view_clip_y1; y += th)
            for (x = -ox - off_x; x < (float)rb4_view_clip_x1;
                 x += tw) {
                if (B->cache[0])
                    draw_cache_spans(g, B->cache[0], B->spans[0],
                                     B->span_count[0], B->cache_w[0],
                                     B->cache_h[0],
                                     (int)floorf(x + 0.5f),
                                     (int)floorf(y + 0.5f));
                else
                    blit(g, sp, x, y, tw, th);
            }
        return;
    }
    draw_bg_layer(g, 0, B->back1_sprite, B->back1_w, B->back1_h,
                  B->back1_parallax, B->back1_anchor, voff);
    if (B->back2_anchor != 2)
        draw_bg_layer(g, 2, B->back2_sprite, B->back2_w, B->back2_h,
                      B->back2_parallax, B->back2_anchor, voff);
}

/* Retangulo arredondado (pilula do medidor de estrelas). */
static void fill_pill(Rb4Game *g, int x, int y, int w, int h,
                      uint32_t color)
{
    int yy;
    float r = h * 0.5f;
    for (yy = 0; yy < h; yy++) {
        float dy = (float)yy + 0.5f - r;
        float dx = sqrtf(r * r - dy * dy > 0.0f ? r * r - dy * dy : 0.0f);
        int inset = (int)(r - dx);
        fill_rect(g, x + inset, y + yy, w - 2 * inset, 1, color);
    }
}

static const char *medal_sprite_name(int medal)
{
    return medal == RB4_MEDAL_GOLD ? "rb4-medalha-ouro" :
           medal == RB4_MEDAL_SILVER ? "rb4-medalha-prata" :
           "rb4-medalha-bronze";
}

static void draw_medal(Rb4Game *g, int medal, float cx, float cy,
                       float size)
{
    int idx = rb4_sprite_index(g, medal_sprite_name(medal));
    if (idx >= 0)
        blit(g, &g->sprites[idx], cx - size * 0.5f, cy - size * 0.5f,
             size, size);
    else /* v133 copia parcial: medalha nao some */
        draw_disc(g, cx, cy, size * 0.42f,
                  medal == RB4_MEDAL_GOLD ? 0xFFFFC61Au :
                  medal == RB4_MEDAL_SILVER ? 0xFFC9D4DCu :
                                              0xFFC47A3Au);
}

/* HUD v7/v8 (pedido do Lucas): sem timer e sem contador numerico.
 * Coracoes (vidas) no canto superior esquerdo; medidor de estrelas
 * menor e mais a direita no superior direito, sem marcas de
 * separacao, enchendo conforme a coleta, com SOMENTE a maior
 * medalha conquistada ate agora (33% bronze, 66% prata, 100% ouro)
 * a ESQUERDA dele (correcao do Lucas, como nos videos) — nunca as
 * tres de uma vez. */
/* v150 (Lucas): +30% de zoom na camera do gameplay
 * (era +22% na v149). Recorte 984,6x553,8 ampliado p/ 1280x720 com bilinear
 * em ponto fixo, antes do HUD (HUD/menus/title nao
 * mudam). v117: recorte CENTRAL FIXO, como o experimento
 * que o Lucas aprovou; a janela movel da v116 colava a
 * bola no centro e fazia o mundo balancar (arena do
 * chefe deslizando, plato vertical em todo pulo).
 * Mapas estaticos calculados 1x (antes: ~16 KB de stack
 * e float refeito a cada frame). */
/* v161 frente B: interpola 2 pixels ARGB opacos, peso w 0..128.
 * Canais empacotados em dois pares (R,B) e (A,G) com mascara apos
 * o shift; erro maximo 1/255 vs conta exata (bench_bilin.c).
 * O framebuffer da cena e opaco (alfa FF: blend_px/fill opacos),
 * entao interpolar reto == premultiplicado; alfa tambem interpola
 * como canal, sem franja preta de transparente. */
/* noinline: com inline o compilador extrai os canais antes da
 * comparacao do flat-skip (6 instrucoes desperdicadas em ~3/4
 * dos pixels no PPC); separado, o caminho flat cai de ~19/15
 * para ~13/10 instrucoes por pixel (disassembly xenon-gcc). */
#if defined(__GNUC__)
__attribute__((noinline))
#endif
static uint32_t zoom_lerp_px(uint32_t a, uint32_t b, int w)
{
    int iw = 128 - w;
    uint32_t rb = (((a & 0x00FF00FFu) * (unsigned int)iw +
                    (b & 0x00FF00FFu) * (unsigned int)w) >> 7) &
                  0x00FF00FFu;
    uint32_t ag = ((((a >> 8) & 0x00FF00FFu) * (unsigned int)iw +
                    ((b >> 8) & 0x00FF00FFu) * (unsigned int)w) >> 7) &
                  0x00FF00FFu;
    return rb | (ag << 8);
}

/* v164 frente-fps: mesmo corpo do zoom_lerp_px, inline. So usado
 * onde o flat-skip ja separou a==b (bloco de 13 do passe
 * horizontal e fallback do vertical): a extracao de canais fica
 * dentro do ramo do lerp (conferido no disassembly xenon-gcc;
 * ~18 instrucoes contra 22+chamada do noinline). As bordas do
 * passe horizontal seguem no zoom_lerp_px noinline. */
static inline uint32_t zoom_lerp_inl(uint32_t a, uint32_t b, int w)
{
    int iw = 128 - w;
    uint32_t rb = (((a & 0x00FF00FFu) * (unsigned int)iw +
                    (b & 0x00FF00FFu) * (unsigned int)w) >> 7) &
                  0x00FF00FFu;
    uint32_t ag = ((((a >> 8) & 0x00FF00FFu) * (unsigned int)iw +
                    ((b >> 8) & 0x00FF00FFu) * (unsigned int)w) >> 7) &
                  0x00FF00FFu;
    return rb | (ag << 8);
}

/* v161 frente B: no-tree-vectorize OBRIGATORIO nesta funcao.
 * Com -O3 -maltivec o xenon-gcc (16.2.0) vetoriza o passe
 * vertical e gera loop VMX que le registradores vetoriais
 * nunca escritos (v27-v30 no disassembly) e ignora os pesos
 * w/iw -- mesma familia de ma-compilacao do hang 1->2.
 * Reproduzido em funcao isolada equivalente; com o atributo
 * o loop sai escalar correto (13 instrucoes/px no flat-skip,
 * 25 no lerp). Nao remover sem auditar o ELF da variante. */
#if defined(__GNUC__)
__attribute__((optimize("no-tree-vectorize")))
#endif
static void apply_camera_zoom(Rb4Game *g)
{
    /* v161 frente B (serrilhados pretos, foto fase 2): a expansao
     * nearest da v150 duplicava pixels de borda de 1 px em degraus
     * (e a apresentacao 1080p nearest 1,5x duplicava de novo).
     * Agora bilinear separavel em ponto fixo (peso 0..128), mesmo
     * recorte/zoom +30% e mesmo centro: passe horizontal
     * 985->1280 nas 554 linhas do recorte, depois vertical
     * 554->720. In-place de tras para frente nos dois passes:
     * no horizontal, destino x so sobrescreve fonte >= x, que
     * nenhum destino menor ainda le (verificado por forca bruta
     * sobre o mapa); no vertical idem, exceto a linha-fonte 1,
     * ainda necessaria ao destino y=0 depois de y=1 escrito --
     * por isso as linhas 0..1 vao para um stash estatico de
     * 10 KB antes do passe vertical. Flat-skip: vizinhos iguais
     * (78% horizontal / 74% vertical no frame da foto) copiam sem
     * multiplicar. HUD/menus/titulo desenham depois, fora do
     * zoom, como antes. Texturas intocadas. */
    /* v165/v176: mapas por zoom (0=+30% fase 1, 1=+5%
     * fases 2-75, 2=chefe), calculados 1x cada. */
    static short xa[3][RB4_SCREEN_W], xb[3][RB4_SCREEN_W];
    static short ya[3][RB4_SCREEN_H], yb[3][RB4_SCREEN_H];
    static unsigned char fx[3][RB4_SCREEN_W], fy[3][RB4_SCREEN_H];
    int zm = rb4_zoom_crop_w == 985 ? 0
             : rb4_zoom_crop_w == 960 ? 2 : 1;
#if defined(__GNUC__)
    static uint32_t stash[2 * RB4_SCREEN_W]
        __attribute__((aligned(32)));
#else
    static uint32_t stash[2 * RB4_SCREEN_W];
#endif
    static int mapas_prontos[3] = { 0, 0, 0 };
    /* origem/inverso por zoom, mesmo centro. */
    const float ox = zm == 2 ? 160.0f : zm ? 30.4762f : 147.6923f;
    const float oy = zm == 2 ? 90.0f : zm ? 17.1429f : 83.0769f;
    const float inv = zm == 2 ? 0.75f
                      : zm ? 0.95238095f : 0.76923077f;
    int x, y;
    if (!mapas_prontos[zm]) {
        for (x = 0; x < RB4_SCREEN_W; x++) {
            float s = ox + x * inv - (float)rb4_zoom_off_x;
            int i = (int)floorf(s);
            int w = (int)((s - (float)i) * 128.0f + 0.5f);
            xa[zm][x] = (short)(i < 0 ? 0 : i > rb4_zoom_crop_w - 1
                                            ? rb4_zoom_crop_w - 1 : i);
            xb[zm][x] = (short)(i + 1 < 0 ? 0
                            : i + 1 > rb4_zoom_crop_w - 1
                                  ? rb4_zoom_crop_w - 1 : i + 1);
            /* v162: w==0 => lerp(a,b,0)==a exato; xb=xa faz
             * cair no flat-skip (resultado identico). */
            if (w == 0) xb[zm][x] = xa[zm][x];
            fx[zm][x] = (unsigned char)(w > 128 ? 128 : w);
        }
        for (y = 0; y < RB4_SCREEN_H; y++) {
            float s = oy + y * inv - (float)rb4_zoom_off_y;
            int i = (int)floorf(s);
            int w = (int)((s - (float)i) * 128.0f + 0.5f);
            ya[zm][y] = (short)(i < 0 ? 0 : i > rb4_zoom_crop_h - 1
                                            ? rb4_zoom_crop_h - 1 : i);
            yb[zm][y] = (short)(i + 1 < 0 ? 0
                            : i + 1 > rb4_zoom_crop_h - 1
                                  ? rb4_zoom_crop_h - 1 : i + 1);
            fy[zm][y] = (unsigned char)(w > 128 ? 128 : w);
        }
        mapas_prontos[zm] = 1;
    }
    /* Passe horizontal in-place (de tras para frente).
     * v164 frente-fps: o mapa tem periodo exato 13 destinos =
     * 10 fontes para x>=13 (fx/xa/xb conferidos por forca bruta;
     * escala 10/13). Blocos de 13 com os 11 px-fonte em
     * registradores e pesos constantes: flat ~5,4 instrucoes/px
     * contra 12 do loop por mapa (5 loads/px), lerp inline sem
     * chamada. Bordas x>=1274 e x<13 pelo caminho antigo.
     * In-place seguro: o bloco carrega s[0..10] antes de
     * escrever dst[0..12]; o bloco seguinte (a esquerda) le
     * fonte <= xa-1 < x, fora do que este bloco escreveu.
     * Resultado pixel-identico (hash conferido). */
    for (y = 0; y < rb4_zoom_crop_h; y++) {
        uint32_t *row = &g->fb[(size_t)y * RB4_FB_W];
        uint32_t *dst;
        const uint32_t *src;
        int blk;
        if (zm == 2) {
            /* v252 chefe 960->1280 (escala 4/3): periodo
             * exato 4 destinos = 3 fontes (s=0,75x; pesos
             * 0/96/64/32 conferidos contra o mapa), bloco
             * descendente igual aos zm=0/zm=1 da v164/v176,
             * sem loads de mapa nem chamada por pixel.
             * Borda 1276..1279 pelo mapa (clamp xb=959).
             * In-place seguro: carrega s0..s3 antes de
             * escrever; o bloco seguinte le fonte <= src.
             * Pixel-identico (hash 75 fases). */
            uint32_t px0 = row[0];
            for (x = RB4_SCREEN_W - 1; x >= 1276; x--) {
                uint32_t a = row[xa[zm][x]], b = row[xb[zm][x]];
                row[x] = a == b ? a
                                : zoom_lerp_inl(a, b, fx[zm][x]);
            }
            dst = row + 1272;
            src = row + 954;
            for (blk = 0; blk < 319; blk++) {
                uint32_t s0 = src[0], s1 = src[1];
                uint32_t s2 = src[2], s3 = src[3];
                dst[0] = s0;
                dst[1] = s0 == s1 ? s0 : zoom_lerp_inl(s0, s1, 96);
                dst[2] = s1 == s2 ? s1 : zoom_lerp_inl(s1, s2, 64);
                dst[3] = s2 == s3 ? s2 : zoom_lerp_inl(s2, s3, 32);
                dst -= 4;
                src -= 3;
            }
            row[0] = px0;
            continue;
        }
        if (zm) {
            /* v176 +5%: periodo exato 21 destinos = 20 fontes
             * (escala 20/21; mapa s=(20x+10)/21, pesos
             * conferidos sobre o mapa). Blocos de 21 cobrem
             * dst 21..1259, bordas pelo mapa. In-place seguro:
             * carrega s[0..20] antes de escrever dst[0..20], e
             * o bloco seguinte (a esquerda) le fonte <= xa-1.
             * x=0 pre-calculado (xb=1 seria sobrescrito). */
            {
                uint32_t a0 = row[0], b0 = row[1];
                uint32_t px0 = a0 == b0 ? a0
                                        : zoom_lerp_px(a0, b0, 61);
                for (x = RB4_SCREEN_W - 1; x >= 1260; x--) {
                    uint32_t a = row[xa[zm][x]], b = row[xb[zm][x]];
                    row[x] = a == b ? a
                                    : zoom_lerp_px(a, b, fx[zm][x]);
                }
                dst = row + 1239;
                src = row + 1180; /* xa[1239]=1180; desce 21 dest/20 fonte */
                for (blk = 0; blk < 59; blk++) {
                    /* v253: escalares (sem array na pilha);
                     * mesmos pesos/fontes, pixel-identico. */
                    uint32_t s0 = src[0], s1 = src[1], s2 = src[2],
                             s3 = src[3], s4 = src[4], s5 = src[5],
                             s6 = src[6], s7 = src[7], s8 = src[8],
                             s9 = src[9], s10 = src[10], s11 = src[11],
                             s12 = src[12], s13 = src[13], s14 = src[14],
                             s15 = src[15], s16 = src[16], s17 = src[17],
                             s18 = src[18], s19 = src[19], s20 = src[20];
#define ZOOM_D21(j, a_, b_, w)                                         \
                    dst[j] = (a_) == (b_) ? (a_)                       \
                                          : zoom_lerp_inl(a_, b_, w)
                    ZOOM_D21(0, s0, s1, 61);
                    ZOOM_D21(1, s1, s2, 55);
                    ZOOM_D21(2, s2, s3, 49);
                    ZOOM_D21(3, s3, s4, 43);
                    ZOOM_D21(4, s4, s5, 37);
                    ZOOM_D21(5, s5, s6, 30);
                    ZOOM_D21(6, s6, s7, 24);
                    ZOOM_D21(7, s7, s8, 18);
                    ZOOM_D21(8, s8, s9, 12);
                    ZOOM_D21(9, s9, s10, 6);
                    dst[10] = s10; /* fx==0 */
                    ZOOM_D21(11, s10, s11, 122);
                    ZOOM_D21(12, s11, s12, 116);
                    ZOOM_D21(13, s12, s13, 110);
                    ZOOM_D21(14, s13, s14, 104);
                    ZOOM_D21(15, s14, s15, 98);
                    ZOOM_D21(16, s15, s16, 91);
                    ZOOM_D21(17, s16, s17, 85);
                    ZOOM_D21(18, s17, s18, 79);
                    ZOOM_D21(19, s18, s19, 73);
                    ZOOM_D21(20, s19, s20, 67);
#undef ZOOM_D21
                    dst -= 21;
                    src -= 20;
                }
                /* borda esquerda: xb[x] >= x p/ x pequeno, entao
                 * pre-calcula antes de escrever (descendente
                 * lia fonte ja sobrescrita em x=1,2,3,5,6,8). */
                {
                    uint32_t tmp[20];
                    for (x = 1; x <= 20; x++) {
                        uint32_t a = row[xa[zm][x]];
                        uint32_t b = row[xb[zm][x]];
                        tmp[x - 1] = a == b ? a
                                     : zoom_lerp_px(a, b, fx[zm][x]);
                    }
                    for (x = 1; x <= 20; x++) row[x] = tmp[x - 1];
                }
                row[0] = px0;
                continue;
            }
        }
        for (x = RB4_SCREEN_W - 1; x >= 1274; x--) {
            uint32_t a = row[xa[zm][x]], b = row[xb[zm][x]];
            row[x] = a == b ? a : zoom_lerp_inl(a, b, fx[zm][x]);
        }
        dst = row + 1261;
        src = row + 969; /* xa[1261]; bloco desce 13 dest/10 fonte */
        for (blk = 0; blk < 97; blk++) {
            /* v253: escalares, pixel-identico. */
            uint32_t s0 = src[0], s1 = src[1], s2 = src[2],
                     s3 = src[3], s4 = src[4], s5 = src[5],
                     s6 = src[6], s7 = src[7], s8 = src[8],
                     s9 = src[9], s10 = src[10];
#define ZOOM_D13(j, a_, b_, w)                                         \
            dst[j] = (a_) == (b_) ? (a_) : zoom_lerp_inl(a_, b_, w)
            ZOOM_D13(0, s0, s1, 89);
            ZOOM_D13(1, s1, s2, 59);
            ZOOM_D13(2, s2, s3, 30);
            dst[3] = s3; /* fx==0: flat forcado, como no mapa */
            ZOOM_D13(4, s3, s4, 98);
            ZOOM_D13(5, s4, s5, 69);
            ZOOM_D13(6, s5, s6, 39);
            ZOOM_D13(7, s6, s7, 10);
            ZOOM_D13(8, s6, s7, 108);
            ZOOM_D13(9, s7, s8, 79);
            ZOOM_D13(10, s8, s9, 49);
            ZOOM_D13(11, s9, s10, 20);
            ZOOM_D13(12, s9, s10, 118);
#undef ZOOM_D13
            dst -= 13;
            src -= 10;
        }
        for (x = 12; x >= 0; x--) {
            uint32_t a = row[xa[zm][x]], b = row[xb[zm][x]];
            row[x] = a == b ? a : zoom_lerp_inl(a, b, fx[zm][x]);
        }
    }
    memcpy(stash, g->fb, 2 * RB4_SCREEN_W * sizeof(uint32_t));
    /* Passe vertical in-place (de baixo para cima). */
    for (y = RB4_SCREEN_H - 1; y >= 0; y--) {
        uint32_t *dst = &g->fb[(size_t)y * RB4_FB_W];
        const uint32_t *ra = ya[zm][y] < 2
                                 ? stash + (size_t)ya[zm][y] * RB4_SCREEN_W
                                 : &g->fb[(size_t)ya[zm][y] * RB4_FB_W];
        const uint32_t *rb = yb[zm][y] < 2
                                 ? stash + (size_t)yb[zm][y] * RB4_SCREEN_W
                                 : &g->fb[(size_t)yb[zm][y] * RB4_FB_W];
        int w = fy[zm][y];
        if (w == 0 || ra == rb) {
            memcpy(dst, ra, RB4_SCREEN_W * sizeof(uint32_t));
            continue;
        }
        /* v162: w==128 => lerp(a,b,128)==b exato (25 linhas);
         * memcpy no lugar do loop, resultado identico. */
        if (w == 128) {
            memcpy(dst, rb, RB4_SCREEN_W * sizeof(uint32_t));
            continue;
        }
        /* v164 frente-fps: grupos de 8 comparando pares de
         * 64 bits (4 cmpd + 4 std no todo-flat: ~3,3
         * instrucoes/px contra ~7,5 dos grupos de 4 da v162);
         * fora do todo-flat, flat-skip + lerp inline por pixel.
         * Exige fb alinhado em 8 B (linhas tem stride 5120 e o
         * stash e alinhado); sem alinhamento, grupos de 4 da
         * v162. Resultado pixel-identico (hash conferido). */
        if ((((uintptr_t)g->fb) & 7u) == 0) {
            for (x = 0; x < RB4_SCREEN_W; x += 8) {
                uint64_t a0, a1, a2, a3, b0, b1, b2, b3;
                memcpy(&a0, ra + x, 8);
                memcpy(&a1, ra + x + 2, 8);
                memcpy(&a2, ra + x + 4, 8);
                memcpy(&a3, ra + x + 6, 8);
                memcpy(&b0, rb + x, 8);
                memcpy(&b1, rb + x + 2, 8);
                memcpy(&b2, rb + x + 4, 8);
                memcpy(&b3, rb + x + 6, 8);
                if (a0 == b0 && a1 == b1 && a2 == b2 && a3 == b3) {
                    memcpy(dst + x, &a0, 8);
                    memcpy(dst + x + 2, &a1, 8);
                    memcpy(dst + x + 4, &a2, 8);
                    memcpy(dst + x + 6, &a3, 8);
                } else {
                    /* v253: usa os pares ja carregados (antes
                     * relia ra/rb por pixel; escrita e leitura
                     * no mesmo indice ascendente, entao o
                     * valor e o mesmo mesmo com ra/rb == dst).
                     * Pixel-identico (hash 75 fases). */
                    uint32_t av[8], bv[8];
                    int k;
                    memcpy(av, &a0, 8); memcpy(av + 2, &a1, 8);
                    memcpy(av + 4, &a2, 8); memcpy(av + 6, &a3, 8);
                    memcpy(bv, &b0, 8); memcpy(bv + 2, &b1, 8);
                    memcpy(bv + 4, &b2, 8); memcpy(bv + 6, &b3, 8);
                    for (k = 0; k < 8; k++) {
                        uint32_t a = av[k], b = bv[k];
                        dst[x + k] = a == b ? a
                                            : zoom_lerp_inl(a, b, w);
                    }
                }
            }
            continue;
        }
        /* v162: grupos de 4 com caminho todo-flat, caminho de
         * reserva sem alinhamento de 8 B no fb. */
        for (x = 0; x < RB4_SCREEN_W; x += 4) {
            uint32_t a0 = ra[x], a1 = ra[x + 1];
            uint32_t a2 = ra[x + 2], a3 = ra[x + 3];
            uint32_t b0 = rb[x], b1 = rb[x + 1];
            uint32_t b2 = rb[x + 2], b3 = rb[x + 3];
            if (a0 == b0 && a1 == b1 && a2 == b2 && a3 == b3) {
                dst[x] = a0; dst[x + 1] = a1;
                dst[x + 2] = a2; dst[x + 3] = a3;
            } else {
                dst[x] = a0 == b0 ? a0 : zoom_lerp_px(a0, b0, w);
                dst[x + 1] = a1 == b1 ? a1 : zoom_lerp_px(a1, b1, w);
                dst[x + 2] = a2 == b2 ? a2 : zoom_lerp_px(a2, b2, w);
                dst[x + 3] = a3 == b3 ? a3 : zoom_lerp_px(a3, b3, w);
            }
        }
    }
    /* Restaura camera/clip: HUD, barra do chefe, titulo e wipe
     * desenham em coordenadas finais, como antes. */
    if (rb4_zoom_shift) {
        g->cam_x -= (float)rb4_zoom_off_x;
        g->cam_y -= (float)rb4_zoom_off_y;
        rb4_zoom_shift = 0;
        rb4_view_clip_x1 = RB4_FB_W;
        rb4_view_clip_y1 = RB4_FB_H;
    }
}
static void draw_hud(Rb4Game *g)
{
    /* v96: contador de chaves do chefe 75 (v84, sem o (II) que o
     * Lucas mandou tirar na v85). */
    if (g->boss_keys_active && !g->hide_hud) {
        char kb[16];
        snprintf(kb, sizeof(kb), "%d/3", g->boss_keys_have);
        draw_disc(g, RB4_SCREEN_W / 2.0f - 44.0f, 84.0f, 13.0f,
                  0xFFFFD23Fu);
        fill_rect(g, RB4_SCREEN_W / 2 - 34, 80, 26, 7, 0xFFFFD23Fu);
        draw_text_alpha(g, RB4_SCREEN_W / 2 + 2, 68, kb, 4,
                        0xFFFFFFFFu, 255);
    }
    int i, idx, medal;
    if (g->hide_hud) return;   /* provas de camera (v20) */
    /* Coracoes */
    for (i = 0; i < RB4_MAX_LIVES; i++) {
        idx = rb4_sprite_index(g, i < g->lives ? "rb4-coracao"
                                               : "rb4-coracao-vazio");
        if (idx >= 0)
            blit(g, &g->sprites[idx], 34.0f + (float)i * 58.0f, 22.0f,
                 54.0f, 50.0f);
        else /* v133 copia parcial: coracao nao some */
            draw_disc(g, 61.0f + (float)i * 58.0f, 47.0f, 20.0f,
                      i < g->lives ? 0xFFE0232Eu : 0xFF5A5A5Au);
    }
    /* Medidor de estrelas (estilo da imagem 2 do Lucas), v8: menor
     * (286x36 -> 200x28) e mais para a direita, sem separacoes. */
    {
        const int bx = 975, by = 30, bw = 200, bh = 28;
        int total_pts, pts;
        medal_points(g, &pts, &total_pts);
        float frac = total_pts > 0
                         ? (float)pts / (float)total_pts : 0.0f;
        int fill_w;
        if (frac > 1.0f) frac = 1.0f;
        /* Medalha a esquerda do medidor (como nos videos). */
        medal = rb4_medal_for(pts, total_pts);
        if (medal > RB4_MEDAL_NONE)
            draw_medal(g, medal, (float)bx - 34.0f, (float)by + 14.0f,
                       52.0f);
        fill_pill(g, bx - 3, by - 3, bw + 6, bh + 6, 0xFFFFFFFFu);
        fill_pill(g, bx, by, bw, bh, 0xFFB9D2DEu);
        fill_w = (int)((float)bw * frac);
        if (fill_w > 0) {
            /* Preenchimento amarelo com ponta esquerda arredondada. */
            int yy;
            float r = bh * 0.5f;
            for (yy = 0; yy < bh; yy++) {
                float dy = (float)yy + 0.5f - r;
                float dx = sqrtf(r * r - dy * dy > 0.0f
                                     ? r * r - dy * dy : 0.0f);
                int inset = (int)(r - dx);
                int w = fill_w - inset;
                if (w > 0)
                    fill_rect(g, bx + inset, by + yy, w, 1,
                              yy < bh / 2 ? 0xFFFFC61Au : 0xFFF5A800u);
            }
        }
    }
    (void)medal;
}


/* ------------------------------------------------------------------ */
/* Render v10: terreno procedural por segmento + entidades            */
/* ------------------------------------------------------------------ */

typedef struct {
    uint32_t top, top_dark, body, body_dark, speck;
} Rb4Palette;

static Rb4Palette palette_for(const Rb4Game *g, int kind)
{
    Rb4Palette p;
    if (kind == 1) {          /* madeira */
        p.top = 0xFFB08954u; p.top_dark = 0xFF8A6535u;
        p.body = 0xFF9C7440u; p.body_dark = 0xFF77552Cu;
        p.speck = 0xFF6B4A24u;
    } else if (kind == 2 || g->level.world == 3) {  /* metal fabrica */
        p.top = 0xFF8E9AA6u; p.top_dark = 0xFF5E6A76u;
        p.body = 0xFF6E7B88u; p.body_dark = 0xFF49535Eu;
        p.speck = 0xFF39424Cu;
    } else if (g->level.world == 2) {               /* floresta */
        p.top = 0xFF3FAE2Au; p.top_dark = 0xFF2B7D1Cu;
        p.body = 0xFF5B3A22u; p.body_dark = 0xFF3E2716u;
        p.speck = 0xFF2E1D10u;
    } else {                                        /* colinas */
        p.top = 0xFF74D63Fu; p.top_dark = 0xFF46A81Fu;
        p.body = 0xFF7C4718u; p.body_dark = 0xFF5A2F0Eu;
        p.speck = 0xFF3E2008u;
    }
    return p;
}

/* Preenche o poligono (x1,y1)-(x2,y2)-(x2,y2+depth)-(x1,y1+depth)
 * por colunas, com faixa de topo (grama/metal) e textura simples. */
static void draw_terrain_segment(Rb4Game *g, const Rb4Segment *sg)
{
    Rb4Palette pal = palette_for(g, sg->kind);
    float x1 = sg->x1 - g->cam_x, x2 = sg->x2 - g->cam_x;
    float lo = x1 < x2 ? x1 : x2;
    float hi = x1 < x2 ? x2 : x1;
    int ix0, ix1, x;
    if (hi < -40.0f || lo > RB4_SCREEN_W + 40.0f) return;
    if (hi - lo < 2.0f) {
        /* Parede vertical: retangulo estreito. */
        int top = (int)((sg->y1 < sg->y2 ? sg->y1 : sg->y2) - g->cam_y);
        int bot = (int)((sg->y1 < sg->y2 ? sg->y2 : sg->y1) - g->cam_y);
        fill_rect(g, (int)lo - 7, top, 15, bot - top, pal.body_dark);
        fill_rect(g, (int)lo - 7, top, 4, bot - top, pal.body);
        return;
    }
    ix0 = (int)floorf(lo);
    ix1 = (int)ceilf(hi);
    if (ix0 < 0) ix0 = 0;
    if (ix1 > rb4_view_clip_x1) ix1 = rb4_view_clip_x1;
    for (x = ix0; x < ix1; x++) {
        float wx = (float)x + g->cam_x;
        float t = (wx - sg->x1) / (sg->x2 - sg->x1);
        float surf, bot;
        int y0, y1, y;
        if (t < 0.0f || t > 1.0f) continue;
        surf = sg->y1 + (sg->y2 - sg->y1) * t - g->cam_y;
        bot = surf + sg->depth;
        if (bot > (float)rb4_view_clip_y1)
            bot = (float)rb4_view_clip_y1;
        y0 = (int)floorf(surf);
        y1 = (int)ceilf(bot);
        if (y1 <= 0 || y0 >= rb4_view_clip_y1) continue;
        if (y0 < 0) y0 = 0;
        {
            /* Textura v13 (print do Lucas): grama espessa com franja
             * caindo e terra com pedras ovais embutidas. Determinista
             * em coordenadas do mundo (nao tremula com a camera). */
            int iwx = (int)floorf(wx);
            int grass = (sg->kind == 0 && g->level.world != 3);
            unsigned int th = (unsigned int)(iwx / 7) * 2654435761u;
            int fringe = 17 + (int)((th >> 24) % 10);
            int tooth = ((iwx % 7) + 7) % 7 < 5;
            for (y = y0; y < y1; y++) {
                int d = y - (int)floorf(surf);
                uint32_t c;
                if (grass && d < 14) {
                    c = d < 5 ? 0xFF8FE653u : pal.top;
                } else if (grass && tooth && d < fringe) {
                    c = pal.top_dark;
                } else if (sg->kind != 0 && d < 13) {
                    c = pal.top;
                } else if (sg->kind != 0 && d < 20) {
                    c = pal.top_dark;
                } else {
                    int iwy = y + (int)floorf(g->cam_y);
                    unsigned int hsh = (unsigned int)(iwx * 374761393 +
                                                      iwy * 668265263);
                    hsh = (hsh ^ (hsh >> 13)) * 1274126177u;
                    c = ((hsh >> 24) < 20) ? pal.speck :
                        (d > 110 ? pal.body_dark : pal.body);
                    if (grass) {
                        /* Pedra oval por celula 150x105, centro e
                         * raios por hash da celula. */
                        int cx = iwx / 150, cy = iwy / 105;
                        unsigned int ch = (unsigned int)(cx * 2246822519u ^
                                                         cy * 3266489917u);
                        int rx, ry, ccx, ccy, dx, dy;
                        ch = (ch ^ (ch >> 13)) * 1274126177u;
                        rx = 17 + (int)((ch >> 8) % 26);
                        ry = 9 + (int)((ch >> 16) % 10);
                        ccx = cx * 150 + rx + 6 +
                              (int)((ch >> 20) % (unsigned int)(138 - 2 * rx > 1 ? 138 - 2 * rx : 1));
                        ccy = cy * 105 + ry + 6 +
                              (int)((ch >> 26) % (unsigned int)(93 - 2 * ry > 1 ? 93 - 2 * ry : 1));
                        dx = iwx - ccx; dy = iwy - ccy;
                        if (dx * dx * ry * ry + dy * dy * rx * rx <=
                            rx * rx * ry * ry) {
                            static const uint32_t stone[3] = {
                                0xFF66452Au, 0xFF735231u, 0xFF573A20u
                            };
                            c = stone[(ch >> 4) % 3];
                            if (dy < -ry / 2) c = 0xFF7D5C39u;
                            if (dx * dx * ry * ry + dy * dy * rx * rx >
                                (rx - 3) * (rx - 3) * ry * ry)
                                c = pal.speck;
                        }
                    }
                }
                g->fb[(size_t)y * RB4_FB_W + x] = c;
            }
        }
        /* Borda escura do topo. */
        if (y0 >= 0 && y0 < rb4_view_clip_y1)
            g->fb[(size_t)y0 * RB4_FB_W + x] = pal.top_dark;
    }
}

static void draw_sprite_or_rect(Rb4Game *g, const char *name,
                                float cx, float cy, float w, float h,
                                uint32_t fallback)
{
    int idx = rb4_sprite_index(g, name);
    if (idx >= 0 && g->sprites[idx].px)
        blit(g, &g->sprites[idx], cx - w * 0.5f, cy - h * 0.5f, w, h);
    else
        fill_rect(g, (int)(cx - w * 0.5f), (int)(cy - h * 0.5f),
                  (int)w, (int)h, fallback);
}

/* v218 (Lucas, quadros do original): antes de ver o
 * jogador o laser do Boombox fica vermelho; depois que
 * ve, alterna ligado/desligado acompanhando os bips da
 * bomba-relogio (acende em cada bip, apaga na metade
 * do intervalo ate o proximo, acelerando junto). */
int rb4_boombox_laser_on(const Rb4Enemy *e)
{
    static const float bips[] = {
        0.0f, 0.75f, 1.40f, 1.95f, 2.40f, 2.75f, 3.02f,
        3.24f, 3.42f, 3.57f, 3.69f, 3.79f, 3.87f, 3.93f,
        4.0f
    };
    float decorrido;
    int i;
    if (!e || e->behavior != RB4_BEHAVIOR_BOMB ||
        e->fuse_t <= 0.0f)
        return 1;
    decorrido = 4.0f - e->fuse_t;
    if (decorrido < 0.0f) decorrido = 0.0f;
    for (i = 0; i < 14; i++)
        if (decorrido < bips[i + 1])
            return decorrido - bips[i] <
                   (bips[i + 1] - bips[i]) * 0.5f;
    return 1;
}

/* ---- desenho por item (v73: intercalado por z) ---- */
static void draw_enemy_item(Rb4Game *g, Rb4Enemy *e)
{
    float sx = e->x - g->cam_x, sy = e->y - g->cam_y;
    /* v139: fora da tela com folga nao desenha (pixel
     * identico; o blit so clipava pagando bbox/rotacao). */
    {
        float m = e->draw_w + e->draw_h + e->w + e->h + 128.0f;
        if (sx < -m || sx > 1280.0f + m ||
            sy < -m || sy > 720.0f + m) return;
    }
    if (g->level.boss.present && !g->level.boss.minions_spawned &&
        e->is_minion)
        return;
    if (!e->alive && e->squash_t <= 0.0f) return;
    if (e->sprite >= 0 && g->level.schema_version >= 73) {
        float dw = e->draw_w, dh = e->draw_h;
        float rot = 0.0f;
        /* v111: alien encara o jogador no alcance de tiro;
         * fora dele, segue a direcao da patrulha. */
        int flip = e->flip_by_dir &&
                   ((e->behavior == RB4_BEHAVIOR_ALIEN &&
                     fabsf(g->px - e->x) < 660.0f &&
                     fabsf(g->py - e->y) < 230.0f)
                        ? g->px < e->x : e->dir < 0.0f);
        /* v81: ancora medida no bbox do sprite: ach/boom
         * nasciam enterrados (conteudo 10-14 px abaixo do pe). */
        if (e->behavior == RB4_BEHAVIOR_ACH) sy -= 13.0f;
        else if (e->behavior == RB4_BEHAVIOR_BOOM) sy -= 9.0f;
        if (!e->alive) {
            /* v181 (Lucas): particulas da explosao original
             * (quadros 0134-0145) no lugar do achatado. */
            char nm[48];
            int fi = (int)((0.40f - e->squash_t) * 30.0f);
            int idx;
            if (fi < 0) fi = 0;
            if (fi > 11) fi = 11;
            snprintf(nm, sizeof(nm),
                     "rb4-inimigo-explosao-%d", fi);
            idx = rb4_sprite_index(g, nm);
            if (idx >= 0 && g->sprites[idx].px) {
                draw_sprite_anchor(g, idx, sx, sy, dw, dh,
                                   e->dx, e->dy, 0.0f, 0);
                return;
            }
            dh *= 0.45f;
            dw *= 1.30f;
            sy += (e->draw_h - dh) * 0.25f;
        }
        if (e->behavior == RB4_BEHAVIOR_ROLL ||
            e->behavior == RB4_BEHAVIOR_RAM)
            rot = e->roll_deg;
        if (e->phase_raw == 180.0f) rot = 180.0f; /* alien teto 58 */
        {
            int sprite = e->sprite;
            /* v216/v218 (Lucas): Boombox tombando ao rolar;
             * laser vermelho antes de ver e piscando no
             * ritmo dos bips depois de ver (apagado = quadro
             * original bombBox_0000, botao cinza). */
            if (e->type == RB4_ENEMY_BOMB) {
                rot = e->roll_deg;
                flip = 0;
                if (rb4_boombox_laser_on(e)) {
                    int idx = rb4_sprite_index(g,
                                               "rb4-boombox-laser");
                    if (idx >= 0 && g->sprites[idx].px)
                        sprite = idx;
                }
            }
            /* v232 (Lucas, video v231): Minotauro com
             * capacete (ram, hp>1) desenha sempre a
             * textura taranbox (chifres/capacete), nunca
             * a do quadrado comum. A cena do video
             * reaproveitava um quadrado relabelado ram e
             * ele aparecia sem a textura do Minotauro,
             * girando como losango atras da bolinha. Sem
             * capacete (hp==1) ele ja virou roll e usa
             * sprite2, como no original. */
            if (e->behavior == RB4_BEHAVIOR_RAM && e->hp > 1) {
                int idx = rb4_sprite_index(g,
                    "rb4v71-taranbox-0001-taranbox-23ef42");
                if (idx >= 0 && g->sprites[idx].px)
                    sprite = idx;
            }
            draw_sprite_anchor(g, sprite, sx, sy, dw, dh,
                               e->dx, e->dy, rot, flip);
        }
        /* v209 (Lucas): nada vermelho ao redor do Boombox
         * do chefe 45; so o botao/laser do sprite original. */
        if (e->fuse_t > 0.0f &&
            e->behavior == RB4_BEHAVIOR_BOOM &&
            ((int)(g->level_t * 16.0f) % 2 == 0))
            draw_disc(g, sx, sy - e->h * 0.55f, 10.0f, 0xFFFF3B30u);
        return;
    }
    {
        const char *name =
            e->type == RB4_ENEMY_BLACK ? "rb4-inimigo-chifres" :
            e->type == RB4_ENEMY_FLY ? "rb4-inimigo-voador" :
            e->type == RB4_ENEMY_SPIKY ? "rb4-inimigo-espinhoso" :
            e->type == RB4_ENEMY_ROBOT ? "rb4-inimigo-robo" :
            e->type == RB4_ENEMY_NINJA ? "rb4-inimigo-ninja" :
            e->type == RB4_ENEMY_BOMB ? "rb4-inimigo-bomba" :
            e->type == RB4_ENEMY_ALIEN ? "rb4-inimigo-alien" :
            e->type == RB4_ENEMY_BOOM ? "rb4-inimigo-boom" :
            "rb4-inimigo-quadrado";
        float h = e->alive ? e->h : e->h * 0.32f;
        if (e->type == RB4_ENEMY_SQUARE && e->alive) {
            int idx = rb4_sprite_index(g, name);
            if (idx >= 0 && g->sprites[idx].px)
                blit_rot(g, &g->sprites[idx], sx, sy, e->w, h,
                         e->roll_deg);
            else
                draw_sprite_or_rect(g, name, sx, sy, e->w, h,
                                    0xFF555555u);
        } else {
            draw_sprite_or_rect(g, name, sx,
                                sy + (e->h - h) * 0.5f,
                                e->w, h, 0xFF555555u);
        }
    }
}

static void draw_body_item(Rb4Game *g, Rb4Body *b)
{
    if (b->no_draw) return;
    /* v84: hamPatch e o retangulo preto que cobria o pistao fino
     * da prensa (cilindro preto gigante nas fases 37/45).
     * v215 (Lucas): na 45 ele e o apoio/suporte original das
     * prensas no teto; sem ele as prensas ficam voando. Desenha
     * so na 45 (z = prensa+1, na frente do pistao, como no
     * original); nas outras fases continua suprimido. */
    if (strncmp(b->name, "hamPatch", 8) == 0 &&
        g->level.id != 45) return;
    /* v112: porta de botao (flag4) sobe deslizando ~2,1s;
     * desenhar ate quase sumir em vez de sumir num frame
     * (colisao/timing intactos). */
    if (b->kind == RB4_BODY_DOOR && v71_door_open(g, b) &&
        !((b->flag & 4) && b->y > b->init_y - 90.0f)) return;
    if (b->sprite < 0) return; /* sem sprite: nao inventa desenho */
    /* v139: culling conservador fora da tela. */
    {
        float m = b->w + b->h + fabsf(b->dx) + fabsf(b->dy) + 128.0f;
        float sx = b->x - g->cam_x, sy = b->y - g->cam_y;
        if (sx < -m || sx > 1280.0f + m ||
            sy < -m || sy > 720.0f + m) return;
    }
    draw_sprite_anchor(g, b->sprite, b->x - g->cam_x, b->y - g->cam_y,
                       b->w, b->h, b->dx, b->dy, b->angle, 0);
}

static void draw_spring_item(Rb4Game *g, Rb4Spring *sp)
{
    float squash = sp->anim_t > 0.0f ? 0.55f : 1.0f;
    float deg = 0.0f;
    if (sp->body_idx >= 0 && sp->body_idx < g->level.body_count) {
        /* v161: jumper movel desenha na posicao do corpo;
         * rotacao so o delta do repouso (arte de repouso
         * identica a aprovada). */
        Rb4Body *b = &g->level.bodies[sp->body_idx];
        sp->x = b->x; sp->y = b->y; sp->angle = b->angle;
        deg = b->angle - b->init_angle;
    }
    if (sp->sprite >= 0 && g->level.schema_version >= 73) {
        draw_sprite_anchor(g, sp->sprite, sp->x - g->cam_x,
                           sp->y - g->cam_y, sp->draw_w,
                           sp->draw_h * squash, sp->dx, sp->dy, deg, 0);
        return;
    }
    draw_sprite_or_rect(g, "rb4-mola", sp->x - g->cam_x,
                        sp->y + sp->h * 0.5f - sp->h * squash * 0.5f -
                            g->cam_y,
                        sp->w, sp->h * squash, 0xFFE23B2Eu);
}

static void draw_checkpoint_item(Rb4Game *g, Rb4Checkpoint *c)
{
    float sx = c->x - g->cam_x, sy = c->y - g->cam_y;
    if (sx < -160.0f || sx > 1440.0f ||
        sy < -220.0f || sy > 940.0f) return; /* v139 culling */
    /* v226 (Lucas 2026-12-25): bandeira de checkpoint
     * igual a do original -- mastro (checkStick 13x98) +
     * bandeira vermelha ondulando (checkFlag 33 quadros
     * 46x35 dos dados originais = rb4-flag-01..33), na
     * escala do port (1,4x). Antes era um sprite estatico
     * pequeno (56x92). Base do mastro em c->y (chao). */
    {
        /* v226 perf: indices cacheados (busca linear por
         * nome a cada quadro p/ cada checkpoint). */
        static int stick_idx = -2, flag_idx[33];
        static int cache_base = -1;
        int frame = 1 + (int)(g->level_t * 14.0f) % 33;
        if (cache_base != g->base_sprite_count) {
            int fi;
            cache_base = g->base_sprite_count;
            stick_idx = rb4_sprite_index(g, "rb4-flag-stick");
            for (fi = 0; fi < 33; fi++) {
                char buf[32];
                snprintf(buf, sizeof(buf), "rb4-flag-%02d",
                         fi + 1);
                flag_idx[fi] = rb4_sprite_index(g, buf);
            }
        }
        if (stick_idx >= 0 && g->sprites[stick_idx].px)
            blit(g, &g->sprites[stick_idx],
                 c->x - 9.0f - g->cam_x,
                 c->y - 136.5f - g->cam_y, 18.0f, 137.0f);
        if (flag_idx[frame - 1] >= 0 &&
            g->sprites[flag_idx[frame - 1]].px)
            /* v236 (Lucas): bandeira um pouco mais p/
             * baixo (+18) p/ o mastro com a bolinha
             * amarela do topo aparecer (a bandeira no
             * topo cobria a bolinha quase toda). */
            blit(g, &g->sprites[flag_idx[frame - 1]],
                 c->x - 60.0f - g->cam_x,
                 c->y - 118.5f - g->cam_y, 64.0f, 49.0f);
    }
}

static void draw_hazard_item(Rb4Game *g, Rb4Hazard *h)
{
    Rb4Level *lv = &g->level;
    float cx = h->x + h->w * 0.5f - g->cam_x;
    float cy = h->y + h->h * 0.5f - g->cam_y;
    if (h->type == RB4_HAZARD_SAW && h->sprite >= 0 &&
        lv->schema_version >= 73) {
        /* v96: ourico do mundo 2 meio enterrado na grama, como no
         * original (centro do hazard na linha do terreno nos
         * JSONs; so a metade de cima aparece). Hitbox intacta. */
        if (lv->world == 2)
            rb4_clip_y1 = (int)((h->cy - g->cam_y + 3.0f) *
                                RB4_FB_SCALE);
        draw_sprite_anchor(g, h->sprite, h->cx - g->cam_x,
                           h->cy - g->cam_y, h->draw_w, h->draw_h,
                           h->anchor_dx, h->anchor_dy, h->angle, 0);
        rb4_clip_y1 = 100000;
        return;
    }
    if (h->type == RB4_HAZARD_SPIKES) {
        float sx;
        for (sx = h->x; sx < h->x + h->w - 8.0f; sx += 24.0f) {
            int bx = (int)(sx - g->cam_x);
            int by = (int)(h->y + h->h - g->cam_y);
            int k;
            for (k = 0; k < 12; k++) {
                int hh = (int)(h->h * (1.0f - fabsf((float)k - 6.0f) /
                                                   7.0f));
                if (hh > 0)
                    fill_rect(g, bx + k * 2, by - hh, 2, hh,
                              0xFFC7D2DCu);
            }
        }
    } else if (h->type == RB4_HAZARD_LASER) {
        float f = h->period > 0.1f
                      ? (g->level_t / h->period + h->phase) : 0.0f;
        int active;
        f -= floorf(f);
        active = f < h->duty;
        draw_sprite_or_rect(g, "rb4-laser-emissor", cx,
                            h->y - 16.0f - g->cam_y, 54.0f, 36.0f,
                            0xFF49535Eu);
        if (active)
            fill_rect(g, (int)(cx - h->w * 0.5f),
                      (int)(h->y - g->cam_y),
                      (int)h->w, (int)h->h, 0xFF37E0E8u);
        else
            fill_rect(g, (int)cx - 1, (int)(h->y - g->cam_y), 2,
                      (int)h->h, 0xFF9ADFE6u);
    } else if (h->type == RB4_HAZARD_SAW) {
        draw_sprite_or_rect(g, "rb4-serra", cx, cy, h->w, h->h,
                            0xFFC7D2DCu);
    } else if (h->type == RB4_HAZARD_PRESS) {
        draw_sprite_or_rect(g, "rb4-prensa", cx, cy, h->w, h->h,
                            0xFF49535Eu);
        fill_rect(g, (int)(cx - 8.0f), 0, 16,
                  (int)(h->y - g->cam_y), 0xFF39424Cu);
    } else if (h->type == RB4_HAZARD_WATER) {
        if (lv->procedural_terrain) {
            fill_rect(g, (int)(h->x - g->cam_x),
                      (int)(h->y - g->cam_y),
                      (int)h->w, (int)h->h, 0xFF2E7FD8u);
            fill_rect(g, (int)(h->x - g->cam_x),
                      (int)(h->y - g->cam_y),
                      (int)h->w, 7, 0xFF9AD8F5u);
        }
    } else {
        fill_rect(g, (int)(h->x - g->cam_x), (int)(h->y - g->cam_y),
                  (int)h->w, (int)h->h, 0xFFE85A17u);
        fill_rect(g, (int)(h->x - g->cam_x), (int)(h->y - g->cam_y),
                  (int)h->w, 7, 0xFFFFC61Au);
    }
}

static void draw_crate_item(Rb4Game *g, Rb4Crate *c)
{
    float cx = c->x + c->w * 0.5f - g->cam_x;
    float cy = c->y + c->h * 0.5f - g->cam_y;
    float deg = c->angle * 180.0f / (float)M_PI;
    if (c->sprite >= 0 && g->level.schema_version >= 73) {
        draw_sprite_anchor(g, c->sprite, cx, cy, c->draw_w, c->draw_h,
                           c->dx, c->dy, deg, 0);
        return;
    }
    {
        int idx = g->level.id == 4
                      ? ensure_sprite(g, "rb4-caixa-fase04", 200, 172)
                      : rb4_sprite_index(g, "rb4-crate");
        if (idx >= 0)
            blit_rot(g, &g->sprites[idx], cx, cy, c->w, c->h, deg);
    }
}

static void draw_coin_item(Rb4Game *g, Rb4Coin *c)
{
    int idx;
    if (c->taken) return;
    /* v126/v128: fora do recorte do zoom nem busca sprite
     * (antes 1340x780, maior que o recorte 985x554). */
    if (c->x - g->cam_x < -60.0f ||
        c->x - g->cam_x > (float)rb4_view_clip_x1 + 60.0f ||
        c->y - g->cam_y < -60.0f ||
        c->y - g->cam_y > (float)rb4_view_clip_y1 + 60.0f)
        return;
    idx = rb4_sprite_index(g, "rb4-star");
    if (idx >= 0) {
        /* v81: estrela maior/legivel (era pontinho de 24 px),
         * com brilho pulsante atras. */
        float pulso = 1.0f + 0.10f * sinf(g->level_t * 5.0f +
                                           c->x * 0.05f);
        float sz = 42.0f * pulso;
        draw_disc(g, c->x - g->cam_x, c->y - g->cam_y,
                  sz * 0.33f, 0xFFFFE9A8u); /* v109 halo menor */
        blit(g, &g->sprites[idx], c->x - g->cam_x - sz * 0.5f,
             c->y - sz * 0.5f - g->cam_y, sz, sz);
    } else { /* v133 copia parcial: estrela nao some */
        float pulso = 1.0f + 0.10f * sinf(g->level_t * 5.0f +
                                           c->x * 0.05f);
        draw_disc(g, c->x - g->cam_x, c->y - g->cam_y,
                  15.0f * pulso, 0xFFFFC61Au);
    }
}

static void draw_laser_item(Rb4Game *g, Rb4Sensor *sn)
{
    float x1, y1, x2, y2;
    if (sn->kind != RB4_SENSOR_LASER) return;
    /* v125: culling ANTES de calcular o feixe (laser_beam
     * varre os segmentos da fase; 30 lasers na 50, 13 na 49,
     * a maioria fora da tela). Bbox conservadora do sensor. */
    {
        float reach = sn->aux > 0.5f ? 0.0f
                      : (sn->power > 0.0f ? sn->power : 510.0f);
        float lo_x = (sn->x < sn->x2 ? sn->x : sn->x2) - reach - 90.0f - g->cam_x;
        float hi_x = (sn->x > sn->x2 ? sn->x : sn->x2) + reach + 90.0f - g->cam_x;
        float lo_y = (sn->y < sn->y2 ? sn->y : sn->y2) - reach - 90.0f - g->cam_y;
        float hi_y = (sn->y > sn->y2 ? sn->y : sn->y2) + reach + 90.0f - g->cam_y;
        if (hi_x < -20.0f || lo_x > (float)rb4_view_clip_x1 ||
            hi_y < -20.0f ||
            lo_y > (float)rb4_view_clip_y1 + 9.0f) return;
    }
    /* v134: feixe do update deste frame, sem recalcular.
     * v135: cache so vale p/ mesmo angulo/emissor e laser
     * ligado (reset/respawn e laser fixo longe). */
    if (sn->beam_valid && sn->beam_angle == sn->angle &&
        sn->beam_sx == sn->x && sn->beam_sy == sn->y &&
        (!sn->beam_on || sensor_on(g, sn))) {
        if (!sn->beam_on) return;
        x1 = sn->beam_x1; y1 = sn->beam_y1;
        x2 = sn->beam_x2; y2 = sn->beam_y2;
    } else if (!laser_beam(g, sn, &x1, &y1, &x2, &y2)) {
        sn->beam_valid = 1; sn->beam_on = 0;
        sn->beam_angle = sn->angle;
        sn->beam_sx = sn->x; sn->beam_sy = sn->y;
        return;
    } else {
        sn->beam_x1 = x1; sn->beam_y1 = y1;
        sn->beam_x2 = x2; sn->beam_y2 = y2;
        sn->beam_valid = 1; sn->beam_on = 1;
        sn->beam_angle = sn->angle;
        sn->beam_sx = sn->x; sn->beam_sy = sn->y;
    }
    /* v124: culling do feixe fora do recorte do zoom (fase 50
     * tem 30 lasers; draw_line passo a passo fora da tela era
     * trabalho descartado). Margem p/ emissor/splash. */
    {
        float lo_x = (x1 < x2 ? x1 : x2) - g->cam_x;
        float hi_x = (x1 > x2 ? x1 : x2) - g->cam_x;
        float lo_y = (y1 < y2 ? y1 : y2) - g->cam_y;
        float hi_y = (y1 > y2 ? y1 : y2) - g->cam_y;
        float ex = sn->x - g->cam_x, ey = sn->y - g->cam_y;
        if (ex - 90.0f < lo_x) lo_x = ex - 90.0f;
        if (ex + 90.0f > hi_x) hi_x = ex + 90.0f;
        if (ey - 90.0f < lo_y) lo_y = ey - 90.0f;
        if (ey + 90.0f > hi_y) hi_y = ey + 90.0f;
        if (hi_x < -20.0f || lo_x > (float)rb4_view_clip_x1 ||
            hi_y < -20.0f ||
            lo_y > (float)rb4_view_clip_y1 + 9.0f) return;
    }
    /* v75: feixe fino branco-ciano + laserSplash original
     * animado no impacto (antes vermelho grosso inventado). */
    draw_line(g, x1 - g->cam_x, y1 - g->cam_y,
              x2 - g->cam_x, y2 - g->cam_y, 5, 0xFF1B7F8Cu);
    /* v107: halo era 0x55.. mas fill_rect ignora alfa e
     * escrevia ciano solido; tom escuro opaco = brilho fino. */
    draw_line(g, x1 - g->cam_x, y1 - g->cam_y,
              x2 - g->cam_x, y2 - g->cam_y, 2, 0xFFEFFDFFu);
    /* v84/v102: orbe emissor so na torreta m3 (aux=0), na
     * posicao do sensor (o feixe comeca 36 px a frente, na
     * boca); polilinha m4 tem no ciano pequeno na junta,
     * como no video, sem torreta em cada segmento. */
    if (sn->aux > 0.5f) {
        draw_disc(g, sn->x - g->cam_x, sn->y - g->cam_y, 7.0f,
                  0xFF37E0E8u);
    } else if (sn->direct == 2.0f) {
        /* v123: orbe giratorio original (turrelWheel), 1x por
         * orbe (feixe rot=0), girando com o feixe. */
        if (sn->rot == 0.0f) {
            int eidx = rb4_sprite_index(g, "rb4-turrel-wheel");
            if (eidx >= 0)
                blit_rot(g, &g->sprites[eidx], sn->x - g->cam_x,
                         sn->y - g->cam_y, 153.75f, 153.75f,
                         sn->angle);
        }
    }
    /* v145: laser fixo/varredura (31/32/33/35/42/43/44) ja
     * tem a torreta original como placement, girada onde o
     * feixe e vertical; desenhar o emissor por cima duplicava
     * e cobria a torreta (e com dimensao errada, embaralhado). */
    {
        char nm[32];
        int idx;
        snprintf(nm, sizeof(nm), "rb4-laser-splash-%d",
                 (int)(g->level_t * 12.0f) % 4);
        idx = rb4_sprite_index(g, nm); /* v102: pre-carregado */
        if (idx >= 0)
            blit(g, &g->sprites[idx], x2 - g->cam_x - 25.0f,
                 y2 - g->cam_y - 15.0f, 50.0f, 31.0f);
        else
            draw_disc(g, x2 - g->cam_x, y2 - g->cam_y, 7.0f,
                      0xFF37E0E8u);
    }
}

static void draw_projectile_item(Rb4Game *g, Rb4Projectile *p)
{
    if (!p->alive) return;
    if (p->kind == 2) {
        draw_disc(g, p->x - g->cam_x, p->y - g->cam_y,
                  p->radius, 0xFF8A8F96u);
        draw_disc(g, p->x - g->cam_x - p->radius * 0.3f,
                  p->y - g->cam_y - p->radius * 0.3f,
                  p->radius * 0.45f, 0xFFA8ADB4u);
    } else if (p->kind == 1) {
        draw_disc(g, p->x - g->cam_x, p->y - g->cam_y, 9.0f,
                  0xFF37E0E8u);
    } else {
        /* v75: bullet2 original do emissor (mundo 5), orientado
         * pela velocidade; antes disco amarelo inventado. */
        int idx = rb4_sprite_index(g, "rb4-bullet2"); /* v102 */
        if (idx >= 0) {
            float deg = atan2f(p->vy, p->vx) * 57.2958f + 90.0f;
            blit_rot(g, &g->sprites[idx], p->x - g->cam_x,
                     p->y - g->cam_y, 22.0f, 28.0f, deg);
        } else
            draw_disc(g, p->x - g->cam_x, p->y - g->cam_y, 9.0f,
                      0xFF3A3F46u);
    }
}

static void draw_boss_item(Rb4Game *g)
{
    Rb4Level *lv = &g->level;
    Rb4Boss *b = &lv->boss;
    int blink;
    if (!b->present || b->defeated || b->phase == 3) return;
    /* v81: chefe nunca some piscando; dano treme de leve. */
    blink = b->hurt_t > 0.0f && ((int)(g->level_t * 14.0f) % 2 == 0);
    (void)blink;
    if (b->sprite >= 0 && lv->schema_version >= 73) {
        /* v98: chefe 75 olhos vermelhos rolando, amarelos
         * (base) so cansado; outros como antes. */
        int spr = b->type == 5
                      ? (b->state == 2 ? b->sprite
                                       : (b->angry_sprite >= 0
                                              ? b->angry_sprite
                                              : b->sprite))
                      : b->type == 3
                      /* v207: 45 amarelo calmo/cansado/voltando,
                       * vermelho pulando, no ato C e ao se
                       * recuperar da pisada (grunhido). */
                      ? ((b->state == 1 || b->state == 3 ||
                          b->state == 5 || b->phase == 2 ||
                          (b->phase == 0 && b->state == 0 &&
                           b->shots_left &&
                           b->state_t > 0.7f)) &&
                                 b->state != 2 &&
                                 b->angry_sprite >= 0
                             ? b->angry_sprite : b->sprite)
                      /* v226: machucado mostra a cara brava
                       * (hurt_t), nao a mesma cara de sempre.
                       * v228 chefe 15: bravo so na investida
                       * (e machucado); parado e a cara base
                       * de olhos vermelhos, cansado amarelo
                       * -- antes a fase final era brava
                       * sempre, sem mudar de expressao. */
                      : (((b->type == 1
                               ? (b->state == 1 || b->state == 3 ||
                                  b->state == 4 || b->state == 5 ||
                                  (b->state == 0 &&
                                   b->state_t > 0.8f &&
                                   b->hurt_t <= 0.0f))
                               : (b->phase == 2 ||
                                  b->state == 1)) ||
                          (b->type != 1 && b->hurt_t > 0.0f)) &&
                                 b->angry_sprite >= 0
                             ? b->angry_sprite : b->sprite);
        /* v209/v218/v224 (Lucas): laminas ao redor do
         * chefe 45 giram a 20 quadros/s sempre, com
         * os quadros originais base (6),
         * bravo (12) e parado (10), sem redesenhar. */
        if (b->type == 3 && b->state != 2) {
            int base_i, count_i, fi;
            if (b->phase == 2) { base_i = 18; count_i = 10; }
            else if (b->state == 1 ||
                     b->state == 5 || b->phase == 1 ||
                     (b->phase == 0 && b->state == 0 &&
                      b->shots_left && b->state_t > 0.7f)) {
                base_i = 6; count_i = 12;
            } else { base_i = 0; count_i = 6; }
            fi = base_i + (int)(b->saw_t * 20.0f) % count_i;
            if (b->anim_sprite[fi] >= 0 &&
                b->anim_sprite[fi] < g->sprite_count &&
                g->sprites[b->anim_sprite[fi]].px)
                spr = b->anim_sprite[fi];
        }
        /* v230 (Lucas): dentes do chefe 1 se mexendo --
         * quadros originais base (olhos amarelos, intro),
         * angry (investida/pulo, boca abrindo e fechando)
         * e static (parado/esperando lacaios, olhos
         * vermelhos), 6 quadros a 10 fps como o cansado.
         * Antes era so o quadro 0001: boca congelada. */
        if (b->type == 1 && b->state != 2 &&
            !(b->state == 0 && b->hurt_t > 0.0f)) {
            int base_i = g->boss_intro_t > 0 ? 0
                         : (b->state == 1 || b->state == 4)
                               ? 6 : 12;
            int fi = base_i +
                     (int)(g->level_t * 10.0f) % 6;
            if (b->anim_sprite[fi] >= 0 &&
                b->anim_sprite[fi] < g->sprite_count &&
                g->sprites[b->anim_sprite[fi]].px)
                spr = b->anim_sprite[fi];
        }
        /* v75: sprite cansado original animado (chefes 1-4;
         * chefe 5 nao tem tired nos dados: olhos amarelos). */
        /* v135: copia parcial: slot cansado sem pixels cai
         * p/ o sprite base, nao retangulo marrom. */
        /* v212 (Lucas): voltando da parede (45, state 4)
         * ele ja esta cansado, de olhos amarelos; o som
         * boss_tired dispara nesse estado, nunca com os
         * quadros bravos de olhos vermelhos. */
        if (b->state == 2 ||
            (b->type == 1 && b->state == 0 && b->hurt_t > 0.0f) ||
            (b->type == 3 && b->phase == 0 && b->state == 4)) {
            int ti = b->tired_sprite[b->type == 3
                ? (int)(b->saw_t * 20.0f) % 10
                : (int)(g->level_t * 10.0f) % 10];
            if (ti >= 0 && ti < g->sprite_count &&
                g->sprites[ti].px)
                spr = ti;
        }
        {
            /* Ancora pelo bbox: chefes 2/3/5 enterrados. */
            static const float sobe[6] = {0, 0, 5, 10, 0, 13};
            float oy = (b->type >= 0 && b->type < 6)
                           ? sobe[b->type] : 0.0f;
            /* v230 (Lucas: andando estranho): quadrado
             * tombando apoia na quina e o centro sobe na
             * diagonal; com y fixo a quina enterrava no
             * chao/flutuava. Sobe so o desenho (colisao
             * intacta), pelo excesso da projecao do
             * quadrado girado. */
            if (b->type == 1) {
                float rad = b->angle * 3.14159265f / 180.0f;
                float proj = fabsf(cosf(rad)) +
                             fabsf(sinf(rad));
                if (proj > 1.0f)
                    oy += b->w * 0.5f * (proj - 1.0f);
            }
            float treme = blink ? 4.0f : 0.0f;
            /* v84: chefe 75 zerado (phase 3, resgate) cai de
             * lado, sem olhos amarelos de janela de dano. */
            draw_sprite_anchor(g, spr, b->x - g->cam_x + treme,
                               b->y - g->cam_y - oy,
                               b->canvas_w, b->canvas_h, b->dx, b->dy,
                               b->angle, /* v107: chefe tomba (video) */
                               /* v230: chefe 1 sem flip -- espelhar
                                * + girar invertia o sentido do
                                * tombo andando p/ a esquerda
                                * (idem chefe 45 na v209). */
                               b->type != 3 && b->type != 1 &&
                               b->dir < 0.0f);
        }
        if (b->state == 2 && b->phase != 3 && b->type != 5 &&
            (b->tired_sprite[0] < 0 ||
             b->tired_sprite[0] >= g->sprite_count ||
             !g->sprites[b->tired_sprite[0]].px)) { /* v135 */
            /* Cansado: olhos amarelos (janela de dano). */
            float ex = b->w * 0.17f, ey = -b->h * 0.16f;
            draw_disc(g, b->x - ex - g->cam_x, b->y + ey - g->cam_y,
                      9.0f, 0xFFFFD23Fu);
            draw_disc(g, b->x + ex - g->cam_x, b->y + ey - g->cam_y,
                      9.0f, 0xFFFFD23Fu);
        }
        return;
    }
    {
        char name[32];
        snprintf(name, sizeof(name), "rb4-chefe-%d", b->type);
        draw_sprite_or_rect(g, name, b->x - g->cam_x,
                            b->y + b->draw_dy - g->cam_y,
                            b->draw_w > 0.0f ? b->draw_w : b->w,
                            b->draw_h > 0.0f ? b->draw_h : b->h,
                            0xFF333333u);
    }
}

static void draw_boss_bar(Rb4Game *g)
{
    /* v75: 6 coracoes no topo (antes barra vermelha). */
    Rb4Boss *b = &g->level.boss;
    int i, full, empty;
    if (!b->present || b->defeated || b->phase == 3) return;
    /* v118 resgate; v128: coracoes desde a intro (video m1
     * 10:26); v129: chefe 45 TEM 6 coracoes cinza/pedra no
     * original (video m3 ~474 s) -- a remocao da v127 estava
     * errada. v130: TODOS os chefes sao cinza/pedra (video
     * m1 640/692 s chefe 15, m4 820/855 s chefe 60, m5
     * 715/748 s chefe 75); so o 45 tinha sido corrigido e os
     * outros seguiam vermelhos. v131: semantica do original
     * (videos m1 630/635 s, m4 840 s, m5 745 s): perdido =
     * contorno claro em forma de coracao a ESQUERDA; restante
     * = pedra escura solida a direita (esvazia esq->dir).
     * v172 (foto do Lucas do original): o coracao do chefe
     * tem formato proprio de pedra, angular -- nao e o
     * coracao do jogador pintado de preto. Sprites originais
     * blackHeart_0001 (cheio) e blackHeart_0002 (so contorno)
     * do Level.png/plist, sem redesenhar; o escurecimento
     * manual dos pixels neutros saiu. Geometria mantida:
     * 36x33, espacamento 42, y=16. */
    full = rb4_sprite_index(g, "rb4-coracao-chefe");
    empty = rb4_sprite_index(g, "rb4-coracao-chefe-vazio");
    for (i = 0; i < b->max_hp; i++) {
        float x = RB4_SCREEN_W * 0.5f +
                  (i - (b->max_hp - 1) * 0.5f) * 42.0f;
        int lost = i < b->max_hp - b->hp;
        int idx = lost ? empty : full;
        if (idx >= 0)
            blit(g, &g->sprites[idx], x - 18.0f, 16.0f,
                 36.0f, 33.0f);
        else
            draw_disc(g, x, 32.0f, lost ? 7.0f : 12.0f,
                      lost ? 0xFFCCCCCCu : 0xFF333333u);
    }
}

static void draw_cave_mask(Rb4Game *g)
{
    /* v98: maskPolys sao a area VISIVEL (ar) da caverna; o
     * solido e o complemento. Antes misturava alfa sobre o ar
     * e o mundo 5 lia como negativo. Desenha logo apos o
     * fundo, antes dos placements/vigas. */
    Rb4Level *lv = &g->level;
    int y, i;
    /* v99: bbox por poligono; linha so testa quem cruza.
     * v111: bbox em cache por fase (poligonos sao estaticos
     * nos dados): mesma divisao float, pixel-identico, sem
     * varrer vertices todo frame. */
    static float bb_min[RB4_MAX_MASK_POLYS], bb_max[RB4_MAX_MASK_POLYS];
    static int bb_level = -1, bb_count = -1;
    if (lv->mask_poly_count <= 0) return;
    if (bb_level != lv->id || bb_count != lv->mask_poly_count) {
        for (i = 0; i < lv->mask_poly_count; i++) {
            Rb4MaskPoly *p = &lv->mask_polys[i];
            float mn = 1e30f, mx = -1e30f;
            int j;
            for (j = 0; j < p->nv; j++) {
                if (p->v[j][1] < mn) mn = p->v[j][1];
                if (p->v[j][1] > mx) mx = p->v[j][1];
            }
            bb_min[i] = mn; bb_max[i] = mx;
        }
        bb_level = lv->id; bb_count = lv->mask_poly_count;
    }
    for (y = 0; y < rb4_view_clip_y1; y++) {
        float fy = g->cam_y + (float)y + 0.5f;
        /* v155: intervalos de ar por poligono, unidos depois.
         * Antes todas as interseccoes iam para uma lista so
         * (even-odd global): poligonos sobrepostos pintavam
         * filetes pretos onde a uniao seria visivel. */
        float iv[64][2];
        int n = 0, a, b2, cur = 0;
        for (i = 0; i < lv->mask_poly_count; i++) {
            Rb4MaskPoly *p = &lv->mask_polys[i];
            float xs[32];
            int m = 0, j;
            if (fy < bb_min[i] || fy >= bb_max[i]) continue;
            for (j = 0; j < p->nv; j++) {
                float x1 = p->v[j][0], y1 = p->v[j][1];
                float x2 = p->v[(j + 1) % p->nv][0];
                float y2 = p->v[(j + 1) % p->nv][1];
                if ((y1 > fy) != (y2 > fy) && m < 32)
                    xs[m++] = x1 + (x2 - x1) * (fy - y1) / (y2 - y1)
                              - g->cam_x;
            }
            for (a = 0; a < m; a++)
                for (b2 = a + 1; b2 < m; b2++)
                    if (xs[b2] < xs[a]) {
                        float t = xs[a]; xs[a] = xs[b2]; xs[b2] = t;
                    }
            for (a = 0; a + 1 < m && n < 64; a += 2) {
                iv[n][0] = xs[a]; iv[n][1] = xs[a + 1]; n++;
            }
        }
        for (a = 0; a < n; a++)
            for (b2 = a + 1; b2 < n; b2++)
                if (iv[b2][0] < iv[a][0]) {
                    float t0 = iv[a][0], t1 = iv[a][1];
                    iv[a][0] = iv[b2][0]; iv[a][1] = iv[b2][1];
                    iv[b2][0] = t0; iv[b2][1] = t1;
                }
        {
            /* v206: linha solida pre-preenchida + memcpy por
             * segmento (antes: escrita pixel a pixel da tela
             * quase toda nas fases de caverna). Mesmos
             * segmentos, mesma cor, pixel identico. */
            static uint32_t linha[RB4_FB_W];
            static int linha_pronta;
            uint32_t *row = g->fb + y * RB4_FB_W;
            int ini;
            if (!linha_pronta) {
                int xx;
                for (xx = 0; xx < RB4_FB_W; xx++)
                    linha[xx] = 0xFF06090Du;
                linha_pronta = 1;
            }
            for (a = 0; a < n; a++) {
                int x0 = (int)iv[a][0], x1 = (int)iv[a][1];
                int xe = x0 > rb4_view_clip_x1
                             ? rb4_view_clip_x1 : x0;
                ini = cur < 0 ? 0 : cur;
                if (xe > ini)
                    memcpy(row + ini, linha,
                           (size_t)(xe - ini) *
                               sizeof(uint32_t));
                if (x1 > cur) cur = x1;
            }
            ini = cur < 0 ? 0 : cur;
            if (rb4_view_clip_x1 > ini)
                memcpy(row + ini, linha,
                       (size_t)(rb4_view_clip_x1 - ini) *
                           sizeof(uint32_t));
        }
    }
}

static void draw_particle_item(Rb4Game *g, Rb4ParticlePoint *p)
{
    /* Splash animado: pulsa e sobe, nao sprite fixo. */
    float ph = g->level_t * 2.6f + p->x * 0.013f;
    float f = ph - floorf(ph);
    float scale = 0.65f + 0.55f * sinf(f * (float)M_PI);
    float rise = f * 16.0f;
    if (p->sprite < 0) return;
    draw_sprite_anchor(g, p->sprite, p->x - g->cam_x,
                       p->y - rise - g->cam_y,
                       p->draw_w * scale, p->draw_h * scale,
                       0.5f, 0.5f, 0, 0);
}

static void draw_conv_wheel_item(Rb4Game *g, Rb4ConvWheel *w)
{
    Rb4Conveyor *c;
    float size, rot;
    if (w->conv < 0 || w->conv >= g->level.conveyor_count) return;
    c = &g->level.conveyors[w->conv];
    if (c->wheel_sprite < 0) return;
    size = w->is_roll ? 46.0f : 66.0f;
    rot = c->wheel_angle * 66.0f / size; /* v126 */
    draw_sprite_anchor(g, c->wheel_sprite, w->x - g->cam_x,
                       w->y - size * 0.5f - g->cam_y,
                       size, size, 0.5f, 0.5f, rot, 0);
}

static void draw_player_item(Rb4Game *g)
{
    char name[40];
    int idx;
    /* v164 (Lucas v162: "bolinha flutuando em algumas partes"):
     * o tamanho de desenho era fixo, calibrado na fase 1
     * (raio de colisao 25,36; conteudo do sprite 140/180 do
     * canvas de 68,69 = raio visual 26,7). Nas fases schema73
     * o raio de colisao e 32,40, entao o fundo do sprite
     * ficava 5,7 px logicos acima do apoio (visivel onde a
     * grama nao cobre). Desenho escala com o raio da fase:
     * fase 1 identica (escala 1), demais com o fundo no apoio,
     * mantidos os +8% do Lucas (ja estao nos dois raios). */
    float esc = g->level.player_radius / RB4_PLAYER_RADIUS;
    if (esc < 0.5f) esc = 0.5f;
    if (esc > 2.0f) esc = 2.0f;
    /* v166: particulas pretas (atras do jogador) */
    {
        int i;
        for (i = 0; i < 96; i++) {
            if (g->blk_life[i] <= 0.0f) continue;
            draw_disc(g, g->blk_px[i] - g->cam_x,
                      g->blk_py[i] - g->cam_y,
                      2.5f + g->blk_life[i] * 4.0f, 0xFF000000u);
        }
    }
    /* v165: morte por serra - anjo (quadros do Lucas) +
     * particulas brancas do ponto de contato. */
    if (g->drown_t > 0.0f) {
        /* v165 (Lucas): na agua, bochechas cheias.
         * v196: quadro do personagem atual. */
        snprintf(name, sizeof(name), "rb4-morte-agua-%d",
                 g->character >= 0 && g->character < 8
                     ? g->character : 0);
        idx = rb4_sprite_index(g, name);
        if (idx < 0 || !g->sprites[idx].px)
            idx = rb4_sprite_index(g, "rb4-morte-agua-0");
        if (idx >= 0 && g->sprites[idx].px) {
            blit(g, &g->sprites[idx],
                 g->px - g->cam_x - 34.35f * esc,
                 g->py - g->cam_y - 34.35f * esc,
                 68.69f * esc, 68.69f * esc);
            return;
        }
    }
    if ((g->death_t > 0.0f && g->death_kind == RB4_DEATH_ABYSS) ||
        g->abyss_face) {
        /* cara assustada gritando, caindo sem volta */
        idx = rb4_sprite_index(g, "rb4-morte-abismo-0");
        if (idx >= 0 && g->sprites[idx].px) {
            blit_rot(g, &g->sprites[idx],
                     (g->death_t > 0.0f ? g->death_x : g->px) - g->cam_x,
                     (g->death_t > 0.0f ? g->death_y : g->py) - g->cam_y - 30.8f * esc,
                     184.5f * esc, 184.5f * esc, 0.0f);
            return;
        }
    }
    if (g->death_t > 0.0f &&
        (g->death_kind == RB4_DEATH_SAW ||
         g->death_kind == RB4_DEATH_LASER)) {
        float dur = 0.9f; /* v202: serra 0,9 s; laser idem */
        int i;
        if (g->death_kind == RB4_DEATH_SAW) {
            /* v201 (Lucas): anjo BATENDO ASAS como no
             * original (video dele): quadros 0..3 com as
             * asas p/ cima/meio/baixo/meio, corpo
             * balancando com a batida, fade in
             * (transparente -> opaco) e fade out
             * (opaco -> some) no fim.
             * v202 (Lucas): corpo do MESMO tamanho do
             * jogador (medido no render fase 17: corpo
             * ~79 px contra ~63 px do jogador com
             * 120x105,5 esc; 104x91,4 esc iguala),
             * animacao mais rapida (0,9 s, asas a
             * 20 quadros/s, ciclo ~0,20 s) e subindo
             * mais um pouco. Mantido o aprovado:
             * particulas e anjo surgindo JUNTOS,
             * particulas acompanhando (ate 0,75 s).
             * v203 (Lucas): um pouco mais transparente,
             * estava muito opaco -- teto de opacidade
             * 80% (alfa maximo 204), fade in/out, asas,
             * tamanho do jogador, subida e duracao
             * intocados. Corpo redondo medido no sprite
             * (73x72) e no render; o oval era o
             * comparativo achatando o quadro do port. */
            float el = dur - g->death_t;
            int fi = (int)(el * 20.0f) % 4;
            float f;
            float bob = sinf(el * 31.4159f) * 2.0f * esc *
                        g->gravity_dir;
            unsigned int alpha;
            if (el < 0.28f) f = el / 0.28f;
            else if (el > 0.60f) f = (dur - el) / 0.30f;
            else f = 1.0f;
            f *= 0.80f;
            if (f > 1.0f) f = 1.0f;
            if (f < 0.0f) f = 0.0f;
            alpha = (unsigned int)(f * 255.0f + 0.5f);
            snprintf(name, sizeof(name), "rb4-morte-serra-%d", fi);
            idx = rb4_sprite_index(g, name);
            if (idx >= 0 && g->sprites[idx].px)
                blit_alpha(g, &g->sprites[idx],
                     g->death_x - g->cam_x - 52.0f * esc,
                     g->death_y - g->cam_y - 45.7f * esc + bob,
                     104.0f * esc, 91.4f * esc, alpha);
            if (el < 0.75f)
                for (i = 0; i < 24; i++) {
                    float r = (3.5f - el * 2.7f) * esc;
                    if (r < 1.0f) r = 1.0f;
                    draw_disc(g, g->death_px[i] - g->cam_x,
                              g->death_py[i] - g->cam_y, r,
                              (i % 3) ? 0xFFFFFFFFu : 0xFFB8B8B8u);
                }
        } else {
            /* eletrocutada: alterna esqueleto/olhos rapido */
            int fi = (int)((dur - g->death_t) * 12.0f) % 3;
            snprintf(name, sizeof(name), "rb4-morte-laser-%d", fi);
            idx = rb4_sprite_index(g, name);
            if (idx >= 0 && g->sprites[idx].px)
                blit(g, &g->sprites[idx],
                     g->px - g->cam_x - 42.0f * esc,
                     g->py - g->cam_y - 42.0f * esc,
                     84.0f * esc, 84.0f * esc);
        }
        /* v198: particulas da serra so na 1a etapa (acima);
         * o laser mantem as dele o tempo todo. */
        if (g->death_kind == RB4_DEATH_LASER)
            for (i = 0; i < 24; i++)
                draw_disc(g, g->death_px[i] - g->cam_x,
                          g->death_py[i] - g->cam_y,
                          3.5f * esc, 0xFFFFFFFFu);
        return;
    }
    /* v81: piscar de dano vale p/ qualquer sprite (o frame de
     * dor desenhava por cima e anulava o piscar). */
    /* v141: piscar so jogando; level_t congela em pausa/game
     * over/wipe e a bola sumia a tela inteira (~50% dos game
     * overs, dano fatal seta hurt_blink_t). */
    /* v170: piscar sincronizado com o inicio do dano (antes
     * paridade de level_t*14, fase arbitraria: a cara de dor
     * de 0,1 s podia nascer escondida e so aparecer ~0,03 s).
     * Esconde so na 2a metade do ciclo de 1/7 s contado do
     * dano: visivel desde o primeiro passo. Duracao da
     * janela e invencibilidade intocadas. */
    if (g->state == RB4_STATE_JOGANDO &&
        g->hurt_blink_t > 1.40f /* v165: animacao de dano 0,1s */ && g->drown_t <= 0.0f &&
        ((int)((1.5f - g->hurt_blink_t) * 14.0f) % 2 != 0))
        return;
    /* v75: frames originais por estado (sob demanda, 120x120):
     * afogando > medo (serra perto) > dor > surpresa (queda
     * rapida) > olhos para baixo (queda). Rosto sem rotacao. */
    {
        const char *estado = NULL;
        int frames = 0, code = 0;
        float fps = 10.0f;
        if (g->drown_t > 0.0f) { estado = "dor"; frames = 5; code = 1; }
        else if (g->saw_near > 0.25f) {
            estado = "medo"; frames = 6; code = 2;
        } else if (g->hurt_blink_t > 1.40f /* v165: animacao de dano 0,1s */ &&
                 g->state == RB4_STATE_JOGANDO) {
            estado = "dor"; frames = 5; code = 3;
        } else if (g->sad_t > 0.0f &&
                   g->state == RB4_STATE_JOGANDO) {
            /* v166 (Lucas): caixa caiu na agua = tristeza.
             * Estado "baixo" frame 0 e a cara de boca p/
             * baixo original, ja existe p/ os 8. */
            estado = "baixo"; frames = 1; code = 6;
        } else if (!g->grounded && !g->jumped_air &&
                   g->vy * g->gravity_dir > 950.0f) {
            /* v165 (Lucas): sem cara de assustada ao pular;
             * surpresa/baixo so em queda que nao veio de pulo.
             * Medo de serra e dor nao mudam. */
            estado = "surpresa"; frames = 4; code = 4;
        } else if (!g->grounded && !g->jumped_air &&
                   g->vy * g->gravity_dir > 520.0f) {
            estado = "baixo"; frames = 6; fps = 8.0f; code = 5;
        }
        /* v89 (video do Lucas, bolinha bugando no pulo): a animacao
         * comeca no frame 0 ao entrar no estado (antes o indice
         * vinha de level_t: frame sorteado, muitas vezes um dos
         * invertidos, exibido no instante de maior velocidade). */
        if (code != g->expr_code) {
            g->expr_code = code;
            g->expr_start_t = g->level_t;
        }
        if (estado) {
            float et = g->level_t - g->expr_start_t;
            if (et < 0.0f) et = 0.0f;
            snprintf(name, sizeof(name), "rb4-jogador-%d-%s-%d",
                     g->character, estado,
                     (int)(et * fps) % frames);
            idx = rb4_sprite_index(g, name); /* v106 sem IO render */
            if (idx >= 0 && g->sprites[idx].px) { /* v129 copia parcial */
                /* v89: conteudo 34x34 no canvas 120x120, centro
                 * (60,80). A bola normal desenha o canvas 180 em
                 * 63,6 px = conteudo de 48,4 px; desenhar este
                 * canvas em 224 px dava conteudo de 63,5 px
                 * (+31% de diametro num frame ao cruzar o limiar
                 * da queda: o "esticar" do video). 170,8 px iguala
                 * o conteudo a bola normal; centro do canvas em
                 * py-28,5 poe o centro do conteudo em py. Bilinear
                 * (blit_rot angulo 0), sem o quadriculado do
                 * vizinho mais proximo em upscale. */
                /* v226 (Lucas): rosto triste acompanha a
                 * rotacao da bolinha (virada p/ baixo, o
                 * rosto aparecia virado p/ cima). Centro do
                 * canvas deslocado pelo vetor girado p/ o
                 * conteudo continuar centrado na bolinha.
                 * Demais expressoes seguem sem rotacao. */
                if (code == 6) {
                    float ca = cosf(g->angle), sa = sinf(g->angle);
                    blit_rot(g, &g->sprites[idx],
                             g->px - g->cam_x +
                                 30.8f * esc * sa,
                             g->py - g->cam_y -
                                 30.8f * esc * ca,
                             184.5f * esc, 184.5f * esc,
                             g->angle * 180.0f / (float)M_PI);
                } else
                    blit_rot(g, &g->sprites[idx],
                             g->px - g->cam_x,
                             g->py - g->cam_y - 30.8f * esc,
                             184.5f * esc, 184.5f * esc, 0.0f);
                if (g->drown_t > 0.0f) {
                    /* splash original sobre a agua */
                    char sn[32];
                    int si;
                    snprintf(sn, sizeof(sn), "rb4-splash-%d",
                             (int)(g->level_t * 10.0f) % 4);
                    si = rb4_sprite_index(g, sn);
                    if (si >= 0)
                        blit(g, &g->sprites[si],
                             g->px - g->cam_x - 55.0f,
                             g->py - g->cam_y - 34.0f,
                             110.0f, 110.0f);
                }
                return;
            }
        }
    }
    snprintf(name, sizeof(name), "rb4-bola-%d", g->character);
    idx = rb4_sprite_index(g, name);
    if (idx < 0 || !g->sprites[idx].px) /* v129 copia parcial */
        idx = rb4_sprite_index(g, "rb4-player-red");
    if (idx >= 0 && !g->sprites[idx].px) idx = -1;
    if (idx < 0 && !(g->state == RB4_STATE_JOGANDO &&
                     g->hurt_blink_t > 1.40f /* v165: animacao de dano 0,1s */ &&
                     ((int)((1.5f - g->hurt_blink_t) * 14.0f) % 2 != 0)))
        draw_disc(g, g->px - g->cam_x, g->py - g->cam_y, 25.9f * esc,
                  0xFFE23B2Eu); /* v129: nunca invisivel */
    if (idx >= 0 && !(g->state == RB4_STATE_JOGANDO &&
                      g->hurt_blink_t > 1.40f /* v165: animacao de dano 0,1s */ &&
                      ((int)((1.5f - g->hurt_blink_t) * 14.0f) % 2 != 0))) {
        const Rb4Sprite *sp = &g->sprites[idx];
        float dw = 68.69f * esc, dh = 68.69f * esc; /* v155 +6%+8%, v164 escala */
        if (sp->w > sp->h) dh = dw * (float)sp->h / (float)sp->w;
        else dw = dh * (float)sp->w / (float)sp->h;
        blit_rot(g, sp, g->px - g->cam_x, g->py - g->cam_y, dw, dh,
                 g->angle * 180.0f / (float)M_PI);
    }
}

static void draw_goal_item(Rb4Game *g)
{
    Rb4Level *lv = &g->level;
    float gx, top;
    int frame = 1, idx;
    char buf[64];
    if (lv->goal_hidden || lv->boss.present ||
        lv->goal_kind != 0) return;
    /* v75: fim original e a borda do frame; sem poste/bandeira
     * esticados inventados (bandeira so na fase 1). */
    if (lv->schema_version >= 73) return;
    gx = lv->goal_x + lv->goal_w * 0.5f - g->cam_x;
    top = lv->goal_y - g->cam_y;
    idx = rb4_sprite_index(g, "rb4-flag-stick");
    if (idx >= 0)
        blit(g, &g->sprites[idx], gx - 5.0f, top, 10.0f, lv->goal_h);
    if (g->state == RB4_STATE_FIM)
        frame = 1 + (int)(g->flag_anim * 32.0f);
    if (frame > 33) frame = 33;
    snprintf(buf, sizeof(buf), "rb4-flag-%02d", frame);
    idx = rb4_sprite_index(g, buf);
    if (idx >= 0)
        blit(g, &g->sprites[idx], gx + 4.0f, top + 2.0f, 37.0f, 28.0f);
}

static void draw_special_item(Rb4Game *g, Rb4Special *sp)
{
    if (sp->type == RB4_SPECIAL_BOULDER && sp->sprite >= 0 &&
        g->level.schema_version >= 73) {
        draw_sprite_anchor(g, sp->sprite, sp->x - g->cam_x,
                           sp->y - g->cam_y, sp->draw_w, sp->draw_h,
                           sp->dx, sp->dy,
                           sp->angle * 180.0f / (float)M_PI, 0);
    }
}

static void render_entities(Rb4Game *g)
{
    Rb4Level *lv = &g->level;
    int i;
    /* Esteira procedural so no esquema antigo; v73 usa o
     * placement conveer + rodas (sem barra/setas). */
    if (lv->schema_version < 73) {
        for (i = 0; i < lv->conveyor_count; i++) {
            Rb4Conveyor *c = &lv->conveyors[i];
            Rb4Segment sg;
            memset(&sg, 0, sizeof(sg));
            sg.x1 = c->x1; sg.y1 = c->y1; sg.x2 = c->x2; sg.y2 = c->y2;
            sg.depth = 34.0f; sg.kind = 2;
            draw_terrain_segment(g, &sg);
        }
    }
    for (i = 0; i < lv->moving_count; i++) {
        Rb4Moving *m = &lv->moving[i];
        draw_sprite_or_rect(g, m->kind ? "rb4-plataforma-metal"
                                       : "rb4-plataforma-madeira",
                            m->x - g->cam_x, m->y - g->cam_y,
                            m->w, m->h + 14.0f, 0xFF9C7440u);
    }
    for (i = 0; i < lv->gate_count; i++) {
        Rb4Gate *gt = &lv->gates[i];
        float h = gt->h * (1.0f - gt->open_anim);
        if (h < 4.0f) continue;
        draw_sprite_or_rect(g, "rb4-portao",
                            gt->x + gt->w * 0.5f - g->cam_x,
                            gt->y + gt->h - h * 0.5f - g->cam_y,
                            gt->w, h, 0xFF6E7B88u);
    }
    for (i = 0; i < lv->switch_count; i++) {
        Rb4Switch *sw = &lv->switches[i];
        draw_sprite_or_rect(g, sw->pressed ? "rb4-botao-on"
                                           : "rb4-botao-off",
                            sw->x - g->cam_x, sw->y - 12.0f - g->cam_y,
                            56.0f, 30.0f,
                            sw->pressed ? 0xFF3FAE2Au : 0xFFE23B2Eu);
    }
    for (i = 0; i < lv->spring_count; i++)
        draw_spring_item(g, &lv->springs[i]);
    for (i = 0; i < lv->checkpoint_count; i++)
        draw_checkpoint_item(g, &lv->checkpoints[i]);
    for (i = 0; i < lv->heart_count; i++) {
        if (lv->hearts[i].taken) continue;
        draw_sprite_or_rect(g, "rb4-coracao",
                            lv->hearts[i].x - g->cam_x,
                            lv->hearts[i].y - g->cam_y +
                                sinf(g->level_t * 3.0f) * 5.0f,
                            48.0f, 44.0f, 0xFFE23B2Eu);
    }
    for (i = 0; i < lv->hazard_count; i++)
        draw_hazard_item(g, &lv->hazards[i]);
    for (i = 0; i < lv->enemy_count; i++)
        draw_enemy_item(g, &lv->enemies[i]);
    for (i = 0; i < lv->body_count; i++)
        draw_body_item(g, &lv->bodies[i]);
    for (i = 0; i < lv->sensor_count; i++)
        draw_laser_item(g, &lv->sensors[i]);
    for (i = 0; i < RB4_MAX_PROJECTILES; i++)
        draw_projectile_item(g, &g->projectiles[i]);
    draw_boss_item(g);
    draw_boss_bar(g);
}


/* Desenho procedural das mecanicas especiais v11. */
static void draw_disc(Rb4Game *g, float cx, float cy, float r,
                      uint32_t color)
{
    int y;
    for (y = (int)(cy - r); y <= (int)(cy + r); y++) {
        float dy = (float)y - cy;
        float dx = sqrtf(r * r - dy * dy > 0.0f ? r * r - dy * dy : 0.0f);
        fill_rect(g, (int)(cx - dx), y, (int)(dx * 2.0f), 1, color);
    }
}
static void draw_line(Rb4Game *g, float x1, float y1, float x2, float y2,
                      int thick, uint32_t color)
{
    float dx = x2 - x1, dy = y2 - y1;
    float len = sqrtf(dx * dx + dy * dy);
    int i, n = (int)(len / (thick > 2 ? 2.0f : 1.0f)) + 1; /* v109 linha solida */
    for (i = 0; i <= n; i++) {
        float t = n > 0 ? (float)i / (float)n : 0.0f;
        fill_rect(g, (int)(x1 + dx * t) - thick / 2,
                  (int)(y1 + dy * t) - thick / 2, thick, thick, color);
    }
}
/* Barra de madeira fiel ao print da fase 2 (correcao do Lucas na
 * v18: a estrutura estava fina/diferente do original): retangulo
 * girado de pontas quadradas, madeira clara com contorno marrom,
 * brilho no topo e veios ao longo do comprimento. (x1,y1)-(x2,y2)
 * e a linha de centro; thick e a espessura. */
static void draw_wood_bar(Rb4Game *g, float x1, float y1,
                          float x2, float y2, float thick,
                          float tex_u0, float tex_u1)
{
    float dx = x2 - x1, dy = y2 - y1;
    float len = sqrtf(dx * dx + dy * dy);
    float ux, uy, px, py, half = thick * 0.5f;
    int bx0, by0, bx1, by1, xx, yy;
    /* Textura recortada do print do Lucas (v20): a viga inteira
     * (rb4-madeira-fase02, 294x34) amostrada ao longo da barra;
     * sem o arquivo, cai no desenho procedural abaixo. */
    int tex_idx = ensure_sprite(g, "rb4-madeira-fase02", 294, 34);
    const Rb4Sprite *tex = tex_idx >= 0 ? &g->sprites[tex_idx] : NULL;
    if (len < 1.0f) return;
    ux = dx / len; uy = dy / len;
    px = -uy; py = ux;
    bx0 = (int)(fminf(x1, x2) - half - 2.0f);
    bx1 = (int)(fmaxf(x1, x2) + half + 2.0f);
    by0 = (int)(fminf(y1, y2) - half - 2.0f);
    by1 = (int)(fmaxf(y1, y2) + half + 2.0f);
    if (bx0 < 0) bx0 = 0;
    if (by0 < 0) by0 = 0;
    if (bx1 > RB4_FB_W) bx1 = RB4_FB_W;
    if (by1 > RB4_FB_H) by1 = RB4_FB_H;
    for (yy = by0; yy < by1; yy++) {
        uint32_t *row = g->fb + yy * RB4_FB_W;
        for (xx = bx0; xx < bx1; xx++) {
            float rx = (float)xx + 0.5f - x1;
            float ry = (float)yy + 0.5f - y1;
            float u = rx * ux + ry * uy;
            float v = rx * px + ry * py;
            uint32_t c;
            if (u < 0.0f || u > len || v < -half || v > half)
                continue;
            if (tex && tex->px) {
                /* u: dobradica->ponta = direita->esquerda do print;
                 * v: +half = topo da viga = primeira linha. */
                int tx = (int)((tex_u0 + (tex_u1 - tex_u0) * (u / len)) *
                           (float)(tex->w - 1));
                int ty = (int)((half - v) / thick * (float)(tex->h - 1));
                if (tx < 0) tx = 0;
                if (ty < 0) ty = 0;
                if (tx > tex->w - 1) tx = tex->w - 1;
                if (ty > tex->h - 1) ty = tex->h - 1;
                row[xx] = tex->px[ty * tex->w + tx];
                continue;
            }
            /* Textura medida no print da fase 2 (v19, correcao
             * do Lucas: "ela esta com outra textura"): miolo
             * (196,173,124), luz no topo (212,190,140), sombra
             * embaixo (172,150,104), contorno marrom escuro e
             * veios finos ondulados ao longo do comprimento. */
            if (u < 3.0f || u > len - 3.0f ||
                v < -half + 3.0f || v > half - 3.0f)
                c = 0xFF6E5636u;              /* contorno */
            else if (v > half - 7.0f)
                c = 0xFFD4BE8Cu;              /* luz do topo */
            else if (v < -half + 8.0f)
                c = 0xFFAC9668u;              /* sombra de baixo */
            else if (fabsf(v - thick * 0.14f -
                           sinf(u * 0.045f) * 2.2f) < 1.2f ||
                     fabsf(v + thick * 0.18f -
                           sinf(u * 0.032f + 1.7f) * 2.6f) < 1.2f ||
                     fabsf(v - thick * 0.02f -
                           sinf(u * 0.021f + 4.1f) * 3.0f) < 1.0f)
                c = 0xFFB29464u;              /* veios */
            else
                c = 0xFFC4AD7Cu;              /* miolo do print */
            row[xx] = c;
        }
    }
}

static void render_specials(Rb4Game *g)
{
    Rb4Level *lv = &g->level;
    int i;
    for (i = 0; i < lv->special_count; i++) {
        Rb4Special *sp = &lv->specials[i];
        float sx = sp->x - g->cam_x;
        float sy = sp->y - g->cam_y;
        if (sx < -420.0f || sx > RB4_SCREEN_W + 420.0f) continue;
        switch (sp->type) {
        case RB4_SPECIAL_BOULDER: {
            /* v75: schema>=73 ja desenha o sprite original na
             * ordem z (draw_special_item); nao duplicar. */
            if (lv->schema_version >= 73 && sp->sprite >= 0)
                break;
            /* Fases 3-5: pedra recortada do print do Lucas
             * (rb4-pedra-fase03, sob demanda), girando ao rolar;
             * nas outras fases, o disco desenhado de sempre. */
            int tex = lv->id == 4
                          ? ensure_sprite(g, "rb4-pedra-fase04",
                                          244, 168)
                      : lv->id == 3 || lv->id == 5
                          ? ensure_sprite(g, "rb4-pedra-fase03",
                                          165, 165)
                          : -1;
            if (tex >= 0) {
                blit_rot(g, &g->sprites[tex], sx, sy,
                         lv->id == 4 ? sp->r * 2.58f
                                     : sp->r * 2.0f,
                         sp->r * 2.0f,
                         sp->angle * 180.0f / (float)M_PI);
            } else {
                draw_disc(g, sx, sy, sp->r, 0xFF8A8F96u);
                draw_disc(g, sx - sp->r * 0.3f, sy - sp->r * 0.3f,
                          sp->r * 0.45f, 0xFFA8ADB4u);
                draw_line(g, sx, sy,
                          sx + cosf(sp->angle) * sp->r * 0.8f,
                          sy + sinf(sp->angle) * sp->r * 0.8f, 6,
                          0xFF5E646Cu);
            }
            break;
        }
        case RB4_SPECIAL_CART: {
            /* v49: carrinhos recortados dos prints das fases
             * 4 (andaime com rodas) e 5 (plataforma do trilho),
             * sob demanda; nas outras fases, o desenho de sempre. */
            int tex = lv->id == 4
                          ? ensure_sprite(g, "rb4-carrinho-fase04",
                                          264, 208)
                      : lv->id == 5
                          ? ensure_sprite(g, "rb4-carrinho-fase05",
                                          280, 140)
                          : -1;
            if (tex >= 0) {
                /* v50: tamanho exato da colisao/print, sem
                 * achatar; fase 4 tomba ao empurrar. */
                if (lv->id == 4)
                    blit_rot(g, &g->sprites[tex], sx, sy,
                             sp->w, sp->h,
                             sp->angle * 180.0f / (float)M_PI);
                else
                    blit(g, &g->sprites[tex], sx - sp->w * 0.5f,
                         sy - sp->h * 0.5f, sp->w, sp->h);
                break;
            }
            fill_rect(g, (int)(sx - sp->w * 0.5f),
                      (int)(sy - sp->h * 0.5f), (int)sp->w, 16,
                      0xFFB08954u);
            draw_line(g, sx - sp->w * 0.5f, sy + sp->h * 0.5f - 18.0f,
                      sx + sp->w * 0.5f, sy - sp->h * 0.5f + 16.0f, 10,
                      0xFF8A6535u);
            draw_line(g, sx - sp->w * 0.5f, sy - sp->h * 0.5f + 16.0f,
                      sx + sp->w * 0.5f, sy + sp->h * 0.5f - 18.0f, 10,
                      0xFF8A6535u);
            draw_disc(g, sx - sp->w * 0.36f, sy + sp->h * 0.5f - 12.0f,
                      17.0f, 0xFF4A3220u);
            draw_disc(g, sx + sp->w * 0.36f, sy + sp->h * 0.5f - 12.0f,
                      17.0f, 0xFF4A3220u);
            break;
        }
        case RB4_SPECIAL_SEESAW: {
            float half = sp->w * 0.5f;
            float ca = cosf(sp->angle), sa = sinf(sp->angle);
            draw_line(g, sx - half * ca, sy - half * sa,
                      sx + half * ca, sy + half * sa, 14,
                      0xFFB08954u);
            draw_disc(g, sx, sy + 26.0f, 24.0f, 0xFF8A8F96u);
            break;
        }
        case RB4_SPECIAL_RAMP: {
            /* v55: rampa fixa recortada direto do print da
             * fase 5 (ponta levantada na beira do penhasco,
             * base na grama), sem fulcro e sem espelhar. O
             * sprite cobre x248-290/y222-244 do print, ou
             * seja mundo x818-957/y432-476. */
            int tex = ensure_sprite(g, "rb4-rampa-fase05",
                                    278, 88);
            if (tex >= 0 && g->sprites[tex].px) {
                blit(g, &g->sprites[tex],
                     818.0f - g->cam_x, 432.0f - g->cam_y,
                     139.0f, 44.0f);
            } else {
                draw_line(g, sx, sy,
                          sp->x2 - g->cam_x, sp->y2 - g->cam_y,
                          16, 0xFFD9BE96u);
            }
            break;
        }
        case RB4_SPECIAL_CATAPULT: {
            float arm = sp->state ? -0.9f : 0.55f;
            fill_rect(g, (int)sx - 55, (int)sy + 18, 110, 20,
                      0xFF8A6535u);
            draw_disc(g, sx - 38.0f, sy + 44.0f, 16.0f, 0xFF4A3220u);
            draw_disc(g, sx + 38.0f, sy + 44.0f, 16.0f, 0xFF4A3220u);
            draw_line(g, sx, sy + 18.0f,
                      sx + sinf(arm) * 105.0f, sy + 18.0f - cosf(arm) * 105.0f,
                      12, 0xFFB08954u);
            draw_disc(g, sx + sinf(arm) * 112.0f,
                      sy + 18.0f - cosf(arm) * 112.0f, 20.0f,
                      0xFF6E7B88u);
            break;
        }
        case RB4_SPECIAL_ZIPLINE:
            draw_line(g, sx, sy, sp->x2 - g->cam_x, sp->y2 - g->cam_y,
                      4, 0xFF4A3220u);
            draw_disc(g, sx, sy, 12.0f, 0xFF8A6535u);
            draw_disc(g, sp->x2 - g->cam_x, sp->y2 - g->cam_y, 12.0f,
                      0xFF8A6535u);
            break;
        case RB4_SPECIAL_SWING: {
            /* v50: duas cordas laterais ate a corda-mestra
             * (que fica na arte do print) e assento recortado
             * do print, inclinando com o pendulo. */
            float ex = sx + sinf(sp->angle) * sp->len;
            float ey = sy + cosf(sp->angle) * sp->len;
            float half = (sp->w > 40.0f ? sp->w : 144.0f) * 0.5f;
            float ca = cosf(sp->angle), sa = sinf(sp->angle);
            int tex = lv->id == 4
                          ? ensure_sprite(g, "rb4-balanco-fase04",
                                          160, 64)
                          : -1;
            draw_line(g, sx - half * 0.82f, sy,
                      ex - half * ca, ey - half * sa, 4, 0xFF4A3220u);
            draw_line(g, sx + half * 0.82f, sy,
                      ex + half * ca, ey + half * sa, 4, 0xFF4A3220u);
            if (tex >= 0)
                blit_rot(g, &g->sprites[tex], ex, ey + 8.0f,
                         half * 2.0f, 42.0f,
                         sp->angle * 180.0f / (float)M_PI);
            else
                fill_rect(g, (int)(ex - half), (int)ey,
                          (int)(half * 2.0f), 14, 0xFFB08954u);
            break;
        }
        case RB4_SPECIAL_WINDMILL: {
            int b;
            draw_disc(g, sx, sy, 22.0f, 0xFF8A6535u);
            for (b = 0; b < 4; b++) {
                float a = sp->angle + (float)b * (float)M_PI * 0.5f;
                draw_line(g, sx, sy, sx + cosf(a) * sp->r,
                          sy + sinf(a) * sp->r, 26, 0xFFD8C9A8u);
            }
            break;
        }
        case RB4_SPECIAL_HAMMER: {
            float hx = sx + sinf(sp->angle) * sp->len;
            float hy = sy + cosf(sp->angle) * sp->len;
            draw_line(g, sx, sy, hx, hy, 10, 0xFF6E7B88u);
            draw_disc(g, hx, hy, 46.0f, 0xFF49535Eu);
            draw_disc(g, sx, sy, 16.0f, 0xFF39424Cu);
            break;
        }
        case RB4_SPECIAL_LEVER:
            fill_rect(g, (int)sx - 26, (int)sy + 8, 52, 14, 0xFF6E7B88u);
            draw_line(g, sx, sy + 10.0f,
                      sx + (sp->state ? 34.0f : -34.0f), sy - 44.0f, 8,
                      0xFF39424Cu);
            draw_disc(g, sx + (sp->state ? 36.0f : -36.0f), sy - 48.0f,
                      13.0f, 0xFFE23B2Eu);
            break;
        case RB4_SPECIAL_DRAWBRIDGE: {
            float t = sp->state == 1 ? (sp->t > 1.0f ? 1.0f : sp->t)
                                     : 0.0f;
            float ex = sx + (sp->x2 - sp->x) * t;
            float ey = sy + (sp->y2 - sp->y) * t -
                       (1.0f - t) * fabsf(sp->x2 - sp->x) * 0.85f;
            draw_line(g, sx, sy, ex, ey, 16, 0xFFB08954u);
            break;
        }
        case RB4_SPECIAL_PLANK: {
            /* Portico de madeira fiel ao print da fase 2 (v18):
             * viga grossa (28) de pontas quadradas da dobradica
             * embutida no penhasco ate a ponta livre, poste mais
             * fino (16) bem na ponta apoiando sob a viga ate
             * o chao, parafuso na dobradica. A linha de colisao
             * (dobradica -> ponta livre) e o TOPO da viga: o corpo
             * dela desce 28 px a partir dai. Ao derrubar o poste,
             * ele gira ate deitar no chao p/ a direita e a viga
             * vira rampa, como no video. */
            float ex, ey, t = sp->t > 1.0f ? 1.0f : sp->t;
            float leg_x, leg_top, leg_len, leg_base, la;
            float dx, dy, dl, nx, ny;
            plank_free_end(sp, &ex, &ey);
            ex -= g->cam_x;
            ey -= g->cam_y;
            dx = ex - sx; dy = ey - sy;
            dl = sqrtf(dx * dx + dy * dy);
            if (dl < 1.0f) dl = 1.0f;
            nx = dy / dl; ny = -dx / dl;   /* normal p/ baixo */
            if (ny < 0.0f) { nx = -nx; ny = -ny; }
            leg_x = (sp->x - sp->w) +
                    (sp->len > 1.0f ? sp->len : 36.0f) - g->cam_x;
            /* v52 fase 4: mesinha do print — perna longa do
             * tampo (logo abaixo da caixa) ate o chao do vale;
             * antes era um toquinho e a caixa flutuava. */
            leg_top = lv->id == 4 ? sp->y + 16.0f : sp->y + 24.0f;
            /* v24 (Lucas: "cortar um pedaco da viga menor, ela
             * tambem atravessa o chao"): poste encurtado 14 px.
             * A linha visual do chao (topo da faixa de grama da
             * arte) fica em y2-14=507; a colisao segue em y2=521.
             * Base em pe em 507 e, deitado, centro 8 acima disso
             * (parte de baixo encostando na grama, sem enterrar). */
            leg_len = (lv->id == 4 ? sp->y2 : sp->y2 - 14.0f) -
                      leg_top;
            /* O poste usa phase (queda dele), nao t: quando o
             * jogador empurra a prancha caida para cima (v36),
             * o poste continua deitado no chao. */
            la = (sp->phase > 1.0f ? 1.0f : sp->phase) *
                 (float)M_PI * 0.5f;
            (void)t;
            /* Poste primeiro (a viga passa por cima dele). v21
             * (Lucas: "conserte a viga menor que esta atravessando
             * o chao"): a base apoia EXATAMENTE no chao do vale
             * (sp->y2) em pe — antes era y2+8, enterrada. Ao cair,
             * a base sobe meia espessura (8) conforme gira, de
             * modo que deitado a linha de centro fica 8 acima do
             * chao e a parte de baixo encosta sem enterrar. v22:
             * poste 14 -> 16 e recuo len=12 no level02.json, bem
             * na ponta livre como no print. */
            leg_base = (lv->id == 4 ? sp->y2 : sp->y2 - 14.0f) -
                       sinf(la) * 8.0f - g->cam_y;
            draw_wood_bar(g, leg_x, leg_base,
                          leg_x + sinf(la) * leg_len,
                          leg_base - cosf(la) * leg_len,
                          lv->id == 4 ? 14.0f : 16.0f, 0.18f, 0.82f);
            /* Viga grossa e mais para cima (v21-v23, Lucas:
             * "deixe a viga mais grossa, coloque ela mais para
             * cima, bem na ponta mesmo, como no meu print";
             * na v22 ainda estava baixa: "a viga tem que estar
             * mais para cima"): espessura 28, dobradica em
             * y=348 no level02.json, com o TOPO da viga (linha
             * de colisao, centro 14 abaixo) no nivel da grama
             * do plato final (arte: grama y340..390 do mundo,
             * viga y348..376; print: viga y209..226, grama
             * y192..226), bem na ponta do penhasco. Estendida
             * 8 px p/ dentro dele. O poste acompanha a altura
             * (leg_top = sp->y + 24) e apoia no chao y2=521. */
            {
                float th = lv->id == 4 ? 16.0f : 28.0f;
                draw_wood_bar(g, sx - dx / dl * 8.0f + nx * th * 0.5f,
                              sy - dy / dl * 8.0f + ny * th * 0.5f,
                              ex + nx * th * 0.5f,
                              ey + ny * th * 0.5f, th, 1.0f, 0.0f);
            }
            /* Parafuso da dobradica ja vem na textura do print. */
            break;
        }
        case RB4_SPECIAL_LOOP: {
            float rr = sp->r > 40.0f ? sp->r : 150.0f;
            int k;
            for (k = 0; k < 72; k++) {
                float a = (float)k / 72.0f * 2.0f * (float)M_PI;
                fill_rect(g, (int)(sx + sinf(a) * rr) - 7,
                          (int)(sy + cosf(a) * rr) - 7, 14, 14,
                          0xFFB08954u);
            }
            break;
        }
        default:
            break;
        }
    }
}

typedef struct { int z; int kind; int idx; int seq; } Rb4DrawItem;
enum { DI_PLACEMENT, DI_BODY, DI_ENEMY, DI_SPRING, DI_CRATE,
       DI_SPECIAL, DI_HAZARD, DI_CHECKPOINT, DI_COIN, DI_LASER,
       DI_WHEEL, DI_PARTICLE, DI_MASK, DI_BOSS, DI_PLAYER, DI_TRIANGLE,
       DI_PROJECTILE, DI_GOAL, DI_BOSSKEY };
static int draw_item_cmp(const void *a, const void *b)
{
    const Rb4DrawItem *x = (const Rb4DrawItem *)a;
    const Rb4DrawItem *y = (const Rb4DrawItem *)b;
    if (x->z != y->z) return x->z < y->z ? -1 : 1;
    return x->seq < y->seq ? -1 : (x->seq > y->seq ? 1 : 0);
}

/* v142 chefe 60: na varredura (fase 1) os emissores de cima e
 * de baixo acompanham cada feixe (video mundo 4); placements
 * sao estaticos nas bordas, entao desloca pelo movimento do
 * sensor laser correspondente (vx = x original). */
static float boss60_emitter_dx(Rb4Game *g, const Rb4Placement *pl)
{
    Rb4Level *lv = &g->level;
    int j;
    if (lv->id != 60 || lv->boss.phase != 1) return 0.0f;
    if (pl->sprite < 0 || pl->sprite >= g->sprite_count ||
        !strstr(g->sprites[pl->sprite].name, "laseremitter"))
        return 0.0f;
    for (j = 0; j < lv->sensor_count; j++) {
        Rb4Sensor *sn = &lv->sensors[j];
        if (sn->kind == RB4_SENSOR_LASER && sn->aux > 0.5f &&
            sn->vy != 0.0f && fabsf(pl->cx - sn->vx) < 2.0f)
            return sn->x - sn->vx;
    }
    return 0.0f;
}

/* v249 desempenho (ideia do Lucas: renderizar apenas o que
 * mostra na tela, igual Crash do PS1): entidade fora do
 * recorte do zoom nem entra na lista de desenho (antes so
 * os placements tinham culling; corpos/inimigos/moedas etc.
 * da fase inteira eram ordenados e desenhados/clipados a
 * cada quadro). Margem generosa por tipo: nada visivel some
 * (hash das 75 fases igual ao da v248). */
static int rb4_visivel(Rb4Game *g, float cx, float cy,
                       float ex, float ey)
{
    float sx = cx - g->cam_x, sy = cy - g->cam_y;
    return sx + ex >= -48.0f &&
           sx - ex <= (float)rb4_zoom_crop_w + 48.0f &&
           sy + ey >= -48.0f &&
           sy - ey <= (float)rb4_zoom_crop_h + 48.0f;
}

static void render_gameplay(Rb4Game *g)
{
    Rb4Level *lv = &g->level;
    int i;
    /* v122: desenha ja no recorte do zoom (camera deslocada,
     * clip do recorte); apply_camera_zoom expande in-place e
     * restaura. Sem desenhar a borda descartada nem passe
     * extra de copia. v165: fase 1 +30% (985x554); v176:
     * fases 2-75 +5% (1219x686), pedido do Lucas. */
    if (g->current_level <= 1) {
        rb4_zoom_crop_w = 985; rb4_zoom_crop_h = 554;
        rb4_zoom_off_x = 148; rb4_zoom_off_y = 83;
    } else if (g->current_level == 15 || g->current_level == 30 ||
               g->current_level == 45 || g->current_level == 60 ||
               g->current_level == 75) {
        /* v171: arena de chefe 960x720 preenche a tela */
        rb4_zoom_crop_w = 960; rb4_zoom_crop_h = 540;
        rb4_zoom_off_x = 160; rb4_zoom_off_y = 90;
    } else {
        rb4_zoom_crop_w = 1219; rb4_zoom_crop_h = 686;
        rb4_zoom_off_x = 30; rb4_zoom_off_y = 17;
    }
    rb4_zoom_shift = 1;
    rb4_view_clip_x1 = rb4_zoom_crop_w;
    rb4_view_clip_y1 = rb4_zoom_crop_h;
    g->cam_x += (float)rb4_zoom_off_x;
    g->cam_y += (float)rb4_zoom_off_y;
    if (lv->schema_version >= 73) {
        /* Fundo de tela + tudo intercalado por z (playerZ). */
        static Rb4DrawItem items[1400];
        int n = 0, seq = 0;
        if (lv->background.present) render_screen_background(g);
        else render_background(g);
        draw_cave_mask(g); /* v98: solido da caverna m5 */
        /* v98: cordas das juntas rope (prancha fase 7 flutuava
         * sem cabo). So desenho, posicoes atuais dos corpos. */
        for (i = 0; i < lv->joint_count; i++) {
            Rb4Joint *jt = &lv->joints[i];
            float ax, ay, bx, by;
            int k, steps;
            if (jt->type != RB4_JOINT_ROPE) continue;
            /* v155: corda desenhada pelas ancoras (antes centro
             * a centro: diagonais viravam linha vertical). */
            if (jt->a >= 0 && jt->a < lv->body_count)
                body_anchor_world(&lv->bodies[jt->a],
                                  jt->anchor_ax, jt->anchor_ay,
                                  &ax, &ay);
            else { ax = jt->rest_x; ay = jt->rest_y; }
            if (jt->b >= 0 && jt->b < lv->body_count)
                body_anchor_world(&lv->bodies[jt->b],
                                  jt->anchor_bx, jt->anchor_by,
                                  &bx, &by);
            else { bx = jt->rest_bx; by = jt->rest_by; }
            /* v106: corda fora da tela nao desenha. */
            if ((ax < g->cam_x - 20.0f && bx < g->cam_x - 20.0f) ||
                (ax > g->cam_x + rb4_zoom_crop_w + 20.0f &&
                 bx > g->cam_x + rb4_zoom_crop_w + 20.0f) ||
                (ay < g->cam_y - 20.0f && by < g->cam_y - 20.0f) ||
                (ay > g->cam_y + rb4_zoom_crop_h + 20.0f &&
                 by > g->cam_y + rb4_zoom_crop_h + 20.0f))
                continue;
            /* v146: corda fina continua como no video (antes
             * quadrados 4x4 a cada 6 px = pontilhado). */
            steps = (int)(fabsf(bx - ax) + fabsf(by - ay)) / 3 + 1;
            if (steps > 440) steps = 440;
            for (k = 0; k <= steps; k++) {
                float t = steps ? (float)k / (float)steps : 0.0f;
                fill_rect(g, (int)(ax + (bx - ax) * t - g->cam_x) - 1,
                          (int)(ay + (by - ay) * t - g->cam_y) - 1,
                          2, 2, 0xFF6B4A26u);
            }
        }
        for (i = 0; i < lv->placement_count && n < 1400; i++) {
            Rb4Placement *pl = &lv->placements[i];
            float sx, sy;
            if (pl->layer == 0) continue;
            if (pl->hide_sensor >= 0 &&
                pl->hide_sensor < lv->sensor_count &&
                lv->sensors[pl->hide_sensor].taken)
                continue;
            /* v130: pedra azul do chefe 75 nasce acima da tela
             * (480,-82) e nunca era animada -- espiava ~33 px
             * no topo com a camera alta. Sem desenho ate a
             * queda sincronizada ser decidida (video m5 ~735 s:
             * ela cai e atordoa o chefe). */
            if (lv->id == 75 && pl->sprite >= 0 &&
                pl->sprite < g->sprite_count &&
                strstr(g->sprites[pl->sprite].name,
                       "stone-level-75"))
                continue;
            sx = pl->cx + ((lv->id == 60 && lv->boss.phase == 1) ?
                           boss60_emitter_dx(g, pl) : 0.0f) - g->cam_x; /* v146: sem chamada fora da 60 */
            sy = pl->cy - g->cam_y;
            /* v127: gaiola/princesa da 75 descem ate +310 no
             * resgate; culling sem o dy cortava sempre. */
            if (lv->id == 75 && lv->boss.phase == 3 &&
                pl->sprite >= 0 && pl->sprite < g->sprite_count &&
                (strstr(g->sprites[pl->sprite].name, "cage") ||
                 strstr(g->sprites[pl->sprite].name, "princess"))) {
                float dy = (lv->boss.action_t - 1.0f) * 140.0f;
                if (dy < 0.0f) dy = 0.0f;
                if (dy > 310.0f) dy = 310.0f;
                sy += dy;
            }
            { /* v106: extensao rotacionada (pop-in nas bordas).
               * v111: rot=0 (maioria) sem cosf/sinf por frame;
               * cos(0)=1/sin(0)=0, pixel-identico. */
                float ex, ey;
                if (pl->rot_deg == 0.0f) {
                    ex = pl->w * 0.5f; ey = pl->h * 0.5f;
                } else {
                    /* v126: sem cosf/sinf por placement/quadro;
                     * extensao conservadora (margem ja e 40px) */
                    float m = (pl->w > pl->h ? pl->w : pl->h) * 0.5f;
                    ex = m; ey = m;
                }
                if (pl->repeat_x > pl->w) ex = pl->repeat_x * 0.5f;
                if (sx + ex < -40.0f ||
                    sx - ex > (float)rb4_zoom_crop_w + 40.0f ||
                    sy + ey < -40.0f ||
                    sy - ey > (float)rb4_zoom_crop_h + 40.0f)
                    continue;
            }
            items[n].z = pl->z; items[n].kind = DI_PLACEMENT;
            items[n].idx = i; items[n].seq = seq++; n++;
        }
        for (i = 0; i < lv->body_count && n < 1400; i++) {
            Rb4Body *bd = &lv->bodies[i];
            if (bd->no_draw) continue;
            if (!rb4_visivel(g, bd->x, bd->y,
                             bd->w * 0.5f + bd->radius + 160.0f,
                             bd->h * 0.5f + bd->radius + 160.0f))
                continue;
            items[n].z = lv->bodies[i].z; items[n].kind = DI_BODY;
            items[n].idx = i; items[n].seq = seq++; n++;
        }
        for (i = 0; i < lv->enemy_count && n < 1400; i++) {
            if (!rb4_visivel(g, lv->enemies[i].x, lv->enemies[i].y,
                             lv->enemies[i].w * 0.5f + 96.0f,
                             lv->enemies[i].h * 0.5f + 96.0f))
                continue;
            items[n].z = lv->enemies[i].z; items[n].kind = DI_ENEMY;
            items[n].idx = i; items[n].seq = seq++; n++;
        }
        for (i = 0; i < lv->spring_count && n < 1400; i++) {
            if (!rb4_visivel(g, lv->springs[i].x, lv->springs[i].y,
                             lv->springs[i].draw_w * 0.5f + 96.0f,
                             lv->springs[i].draw_h * 0.5f + 96.0f))
                continue;
            items[n].z = lv->springs[i].z; items[n].kind = DI_SPRING;
            items[n].idx = i; items[n].seq = seq++; n++;
        }
        for (i = 0; i < lv->crate_count && n < 1400; i++) {
            if (!rb4_visivel(g, lv->crates[i].x, lv->crates[i].y,
                             lv->crates[i].draw_w * 0.5f + 96.0f,
                             lv->crates[i].draw_h * 0.5f + 96.0f))
                continue;
            items[n].z = lv->crates[i].z; items[n].kind = DI_CRATE;
            items[n].idx = i; items[n].seq = seq++; n++;
        }
        for (i = 0; i < lv->special_count && n < 1400; i++) {
            Rb4Special *sp2 = &lv->specials[i];
            float ex2 = sp2->w > sp2->draw_w ? sp2->w : sp2->draw_w;
            float ey2 = sp2->h > sp2->draw_h ? sp2->h : sp2->draw_h;
            if (sp2->r * 2.0f > ex2) ex2 = sp2->r * 2.0f;
            if (sp2->r * 2.0f > ey2) ey2 = sp2->r * 2.0f;
            if (!rb4_visivel(g, sp2->x, sp2->y,
                             ex2 * 0.5f + 320.0f, ey2 * 0.5f + 320.0f) &&
                !rb4_visivel(g, sp2->x2, sp2->y2, 320.0f, 320.0f))
                continue;
            items[n].z = lv->specials[i].z;
            items[n].kind = DI_SPECIAL;
            items[n].idx = i; items[n].seq = seq++; n++;
        }
        for (i = 0; i < lv->hazard_count && n < 1400; i++) {
            Rb4Hazard *hz = &lv->hazards[i];
            if (!rb4_visivel(g, hz->x + hz->w * 0.5f,
                             hz->y + hz->h * 0.5f,
                             hz->w * 0.5f + 160.0f,
                             hz->h * 0.5f + 160.0f) &&
                !rb4_visivel(g, hz->cx, hz->cy,
                             hz->draw_w * 0.5f + 160.0f,
                             hz->draw_h * 0.5f + 160.0f))
                continue;
            items[n].z = lv->hazards[i].z; items[n].kind = DI_HAZARD;
            items[n].idx = i; items[n].seq = seq++; n++;
        }
        for (i = 0; i < lv->checkpoint_count && n < 1400; i++) {
            if (!rb4_visivel(g, lv->checkpoints[i].x,
                             lv->checkpoints[i].y - 60.0f,
                             96.0f, 160.0f))
                continue;
            items[n].z = lv->checkpoints[i].z;
            items[n].kind = DI_CHECKPOINT;
            items[n].idx = i; items[n].seq = seq++; n++;
        }
        for (i = 0; i < lv->coin_count && n < 1400; i++) {
            if (!rb4_visivel(g, lv->coins[i].x, lv->coins[i].y,
                             80.0f, 80.0f))
                continue;
            /* v82: estrela no plano do jogador (z=50 do XML ficava
             * atras da pedra/mascara do mundo 5 e sumia; seq antes
             * do jogador mantem a bola por cima ao coletar). */
            items[n].z = lv->coins[i].z > lv->player_z
                             ? lv->coins[i].z : lv->player_z;
            items[n].kind = DI_COIN;
            items[n].idx = i; items[n].seq = seq++; n++;
        }
        { int tri75_idx = -1; float tri75_falta = 1e9f;
        for (i = 0; i < lv->sensor_count && n < 1400; i++) {
            if (lv->sensors[i].kind == RB4_SENSOR_LASER) {
                items[n].z = lv->sensors[i].z; items[n].kind = DI_LASER;
            } else if (lv->sensors[i].kind == RB4_SENSOR_EMITTER &&
                       lv->id == 75) { /* v140: sem aviso 71-74 */
                /* v98: aviso antes do tiro do emissor m5.
                 * v111: burst usa o intervalo atual do ciclo
                 * [period, to1, to2] e o tempo restante dele. */
                Rb4Sensor *sn = &lv->sensors[i];
                int burst_mode = sn->burst > 1 &&
                                 (sn->to1 > 0.0f || sn->to2 > 0.0f);
                float per = sn->period > 0.2f ? sn->period : 2.2f;
                float falta;
                if (burst_mode && sn->state) {
                    float gaps[3];
                    gaps[0] = per;
                    gaps[1] = sn->to1 > 0.0f ? sn->to1 : per;
                    gaps[2] = sn->to2 > 0.0f ? sn->to2 : per;
                    per = gaps[(sn->burst_idx + 2) % 3];
                    falta = sn->burst_t;
                } else {
                    falta = !sn->state ? sn->delay - sn->t
                                       : per - sn->t;
                }
                {
                    float jan = per * 0.35f;
                    if (jan > 0.6f) jan = 0.6f;
                    if (falta > jan || falta < 0.0f) continue;
                }
                /* v130: chefe 75 tem UM triangulo pequeno no
                 * canto superior (video m5 712-752 s), nao um
                 * por emissor nas bordas. Guarda o emissor mais
                 * perto de atirar e desenha um aviso so. */
                if (lv->id == 75) {
                    if (falta < tri75_falta) {
                        tri75_falta = falta; tri75_idx = i;
                    }
                    continue;
                }
                items[n].z = lv->player_z + 1;
                items[n].kind = DI_TRIANGLE;
            } else if (lv->sensors[i].kind == RB4_SENSOR_TRIANGLE) {
                /* v96: triangulo de aviso no caminho por z (a v84
                 * desenhou no esquema antigo e nunca apareceu).
                 * v162: LaserTurner permanente (fullDelay=0) ja
                 * acionado some, como no original. */
                if (lv->sensors[i].taken) continue;
                items[n].z = lv->sensors[i].z;
                items[n].kind = DI_TRIANGLE;
            } else continue;
            items[n].idx = i; items[n].seq = seq++; n++;
        }
        if (tri75_idx >= 0 && n < 1400) {
            items[n].z = lv->player_z + 1;
            items[n].kind = DI_TRIANGLE;
            items[n].idx = tri75_idx; items[n].seq = seq++; n++;
        }
        }
        for (i = 0; i < lv->conv_wheel_count && n < 1400; i++) {
            if (!rb4_visivel(g, lv->conv_wheels[i].x,
                             lv->conv_wheels[i].y, 96.0f, 96.0f))
                continue;
            items[n].z = lv->conv_wheels[i].z;
            items[n].kind = DI_WHEEL;
            items[n].idx = i; items[n].seq = seq++; n++;
        }
        for (i = 0; i < lv->particle_count && n < 1400; i++) {
            if (!rb4_visivel(g, lv->particles[i].x,
                             lv->particles[i].y,
                             lv->particles[i].draw_w * 0.5f + 64.0f,
                             lv->particles[i].draw_h * 0.5f + 64.0f))
                continue;
            items[n].z = lv->particles[i].z;
            items[n].kind = DI_PARTICLE;
            items[n].idx = i; items[n].seq = seq++; n++;
        }
        if (lv->boss.present && n < 1400) {
            items[n].z = lv->boss.z; items[n].kind = DI_BOSS;
            items[n].idx = 0; items[n].seq = seq++; n++;
        }
        if (n < 1400) {
            items[n].z = lv->goal_z; items[n].kind = DI_GOAL;
            items[n].idx = 0; items[n].seq = seq++; n++;
        }
        if (n < 1400) {
            items[n].z = lv->player_z; items[n].kind = DI_PLAYER;
            items[n].idx = 0; items[n].seq = seq++; n++;
        }
        for (i = 0; i < RB4_MAX_PROJECTILES && n < 1400; i++) {
            if (!g->projectiles[i].alive) continue;
            items[n].z = lv->player_z + 2;
            items[n].kind = DI_PROJECTILE;
            items[n].idx = i; items[n].seq = seq++; n++;
        }
        if (g->boss_keys_active) {
            for (i = 0; i < 3 && n < 1400; i++) {
                if (g->boss_key_taken[i] || i != g->boss_keys_have) continue;
                items[n].z = lv->player_z + 1;
                items[n].kind = DI_BOSSKEY;
                items[n].idx = i; items[n].seq = seq++; n++;
            }
        }
        qsort(items, (size_t)n, sizeof(Rb4DrawItem), draw_item_cmp);
        for (i = 0; i < n; i++) {
            int idx = items[i].idx;
            switch (items[i].kind) {
            case DI_PLACEMENT: {
                Rb4Placement *pl = &lv->placements[idx];
                float dy = 0.0f;
                /* v98: gaiola+namorada descem no resgate da 75
                 * (placements nascem acima da tela nos dados). */
                if (lv->id == 75 && lv->boss.phase == 3 &&
                    pl->sprite >= 0 && pl->sprite < g->sprite_count &&
                    (strstr(g->sprites[pl->sprite].name, "cage") ||
                     strstr(g->sprites[pl->sprite].name,
                            "princess"))) {
                    dy = (lv->boss.action_t - 1.0f) * 140.0f;
                    if (dy < 0.0f) dy = 0.0f;
                    if (dy > 310.0f) dy = 310.0f;
                }
                draw_placement(g, pl,
                               pl->cx + ((lv->id == 60 &&
                                          lv->boss.phase == 1) ?
                                             boss60_emitter_dx(g, pl) :
                                             0.0f) -
                                   g->cam_x,
                               pl->cy + dy - g->cam_y);
                break;
            }
            case DI_BODY: draw_body_item(g, &lv->bodies[idx]); break;
            case DI_ENEMY: draw_enemy_item(g, &lv->enemies[idx]); break;
            case DI_SPRING:
                draw_spring_item(g, &lv->springs[idx]); break;
            case DI_CRATE: draw_crate_item(g, &lv->crates[idx]); break;
            case DI_SPECIAL:
                draw_special_item(g, &lv->specials[idx]);
                break;
            case DI_HAZARD:
                draw_hazard_item(g, &lv->hazards[idx]); break;
            case DI_CHECKPOINT:
                draw_checkpoint_item(g, &lv->checkpoints[idx]);
                break;
            case DI_COIN: draw_coin_item(g, &lv->coins[idx]); break;
            case DI_LASER: draw_laser_item(g, &lv->sensors[idx]); break;
            case DI_TRIANGLE: {
                float tx = lv->sensors[idx].x - g->cam_x;
                float ty = lv->sensors[idx].y - g->cam_y;
                int row;
                if (lv->id == 75 &&
                    lv->sensors[idx].kind == RB4_SENSOR_EMITTER) {
                    /* v130: um aviso pequeno (~30 px) no canto
                     * superior do lado do proximo tiro. */
                    float cx = lv->sensors[idx].x +
                               lv->sensors[idx].w * 0.5f;
                    tx = cx < g->cam_x + (float)rb4_zoom_crop_w * 0.5f /* v143: recorte do zoom */
                             ? 44.0f
                             : (float)rb4_zoom_crop_w - 44.0f;
                    ty = 147.0f; /* v131: abaixo do HUD (video m5) */
                    for (row = 0; row < 30; row++) {
                        int half = row * 15 / 30;
                        fill_rect(g, (int)tx - half,
                                  (int)ty - 15 + row,
                                  half * 2, 1, 0xFFFFC400u);
                    }
                    draw_text_centered(g, (int)tx, (int)ty - 6,
                                       "!", 2, 0xFF402010u);
                    break;
                }
                /* v143: centro do sensor (x,y = canto), tambem
                 * no kind 10 da fase 49 (~22 px deslocado). */
                tx += lv->sensors[idx].w * 0.5f;
                ty += lv->sensors[idx].h * 0.5f;
                for (row = 0; row < 44; row++) {
                    int half = row * 26 / 44;
                    fill_rect(g, (int)tx - half, (int)ty - 22 + row,
                              half * 2, 1, 0xFFFFC400u);
                }
                draw_text_centered(g, (int)tx, (int)ty - 8, "!", 3,
                                   0xFF402010u);
                break;
            }
            case DI_WHEEL:
                draw_conv_wheel_item(g, &lv->conv_wheels[idx]);
                break;
            case DI_PARTICLE:
                draw_particle_item(g, &lv->particles[idx]);
                break;
            case DI_MASK: break; /* v98: mascara apos o fundo */
            case DI_BOSS: draw_boss_item(g); break;
            case DI_GOAL: draw_goal_item(g); break;
            case DI_PLAYER: draw_player_item(g); break;
            case DI_PROJECTILE:
                draw_projectile_item(g, &g->projectiles[idx]);
                break;
            case DI_BOSSKEY: {
                /* v84: chave dourada de verdade (antes disco/moeda). */
                float kx = g->boss_key_x[idx] - g->cam_x;
                float ky = g->boss_key_y[idx] - g->cam_y +
                           sinf(g->level_t * 3.0f) * 6.0f;
                draw_disc(g, kx - 14.0f, ky, 15.0f, 0xFFFFD23Fu);
                draw_disc(g, kx - 14.0f, ky, 7.0f, 0xFF8A5A00u);
                fill_rect(g, (int)kx, (int)ky - 4, 34, 8, 0xFFFFD23Fu);
                fill_rect(g, (int)kx + 22, (int)ky + 4, 7, 12,
                          0xFFFFD23Fu);
                fill_rect(g, (int)kx + 31, (int)ky + 4, 7, 9,
                          0xFFFFD23Fu);
                break;
            }
            default: break;
            }
        }
        render_specials(g); /* legados nao-pedra, se houver */
        apply_camera_zoom(g); /* v150 +30% */
        draw_boss_bar(g);
        draw_hud(g);
        return;
    }
    /* Esquema antigo (fase 1 aprovada): ordem de sempre. */
    {
        int art_covers_screen = 0;
        for (i = 0; i < lv->placement_count; i++) {
            Rb4Placement *pl = &lv->placements[i];
            float sx, sy;
            if (pl->layer == 0 || pl->rot_deg != 0.0f) continue;
            if (!g->sprites[pl->sprite].opaque) continue;
            sx = pl->cx - g->cam_x;
            sy = pl->cy - g->cam_y;
            if (sx - pl->w * 0.5f <= 0.0f &&
                sx + pl->w * 0.5f >= (float)rb4_zoom_crop_w &&
                sy - pl->h * 0.5f <= 0.0f &&
                sy + pl->h * 0.5f >= (float)rb4_zoom_crop_h) {
                art_covers_screen = 1;
                break;
            }
        }
        if (!art_covers_screen) render_background(g);
    }
    for (i = 0; i < lv->placement_count; i++) {
        Rb4Placement *pl = &lv->placements[i];
        float sx, sy;
        if (pl->layer == 0 || pl->layer == 2) continue;
        if (pl->hide_sensor >= 0 && pl->hide_sensor < lv->sensor_count &&
            lv->sensors[pl->hide_sensor].taken)
            continue;
        sx = pl->cx - g->cam_x;
        sy = pl->cy - g->cam_y;
        if (sx + pl->w < -200.0f ||
            sx - pl->w > (float)rb4_zoom_crop_w + 200.0f)
            continue;
        if (sy + pl->h < -200.0f ||
            sy - pl->h > (float)rb4_zoom_crop_h + 200.0f)
            continue;
        draw_placement(g, pl, sx, sy);
    }
    if (lv->procedural_terrain) {
        for (i = 0; i < lv->segment_count; i++) {
            if (lv->segments[i].x2 <= lv->procedural_terrain_from_x &&
                lv->segments[i].x1 <= lv->procedural_terrain_from_x)
                continue;
            draw_terrain_segment(g, &lv->segments[i]);
        }
    }
    render_entities(g);
    render_specials(g);
    for (i = 0; i < lv->coin_count; i++)
        draw_coin_item(g, &lv->coins[i]);
    for (i = 0; i < lv->crate_count; i++)
        draw_crate_item(g, &lv->crates[i]);
    draw_goal_item(g);
    draw_player_item(g);
    for (i = 0; i < lv->placement_count; i++) {
        Rb4Placement *pl = &lv->placements[i];
        float sx, sy;
        if (pl->layer != 2) continue;
        sx = pl->cx - g->cam_x;
        sy = pl->cy - g->cam_y;
        if (sx + pl->w < -200.0f ||
            sx - pl->w > (float)rb4_zoom_crop_w + 200.0f)
            continue;
        if (sy + pl->h < -200.0f ||
            sy - pl->h > (float)rb4_zoom_crop_h + 200.0f)
            continue;
        draw_placement(g, pl, sx, sy);
    }
    apply_camera_zoom(g); /* v150 +30% */
    draw_hud(g);
}

/* Fundo de tela cheia (menu/abas) a partir do cache reduzido. */
static int draw_screen_bg(Rb4Game *g, const char *name)
{
    int idx = rb4_sprite_index(g, name);
    if (idx >= 0 && g->sprites[idx].scaled) {
        memcpy(g->fb, g->sprites[idx].scaled,
               (size_t)RB4_FB_W * RB4_FB_H * sizeof(uint32_t));
        return 1;
    }
    if (idx >= 0 && g->sprites[idx].px) {
        blit(g, &g->sprites[idx], 0.0f, 0.0f,
             (float)RB4_SCREEN_W, (float)RB4_SCREEN_H);
        return 1;
    }
    fill_rect(g, 0, 0, RB4_SCREEN_W, RB4_SCREEN_H, 0xFF69C93Au);
    return 0;
}

/* Circulo tracejado branco da referencia de Personagens. */
static void draw_dashed_ring(Rb4Game *g, float cx, float cy, float r)
{
    int i;
    for (i = 0; i < 360; i += 3) {
        float rad;
        int x, y;
        if ((i / 18) % 2 != 0) continue; /* tracos de 18 graus */
        rad = (float)i * (float)M_PI / 180.0f;
        x = (int)(cx + cosf(rad) * r);
        y = (int)(cy + sinf(rad) * r);
        fill_rect(g, x - 4, y - 4, 9, 9, 0xFFFFFFFFu);
    }
}

/* Centros da grade 4x2 e das linhas de configuracao em coordenadas
 * logicas 1280x720, medidos nos assets recompostos (ver ABAS.md). */
static const float ball_cx[4] = { 289.0f, 523.0f, 758.0f, 991.0f };
static const float ball_cy[2] = { 272.0f, 492.0f };
static const float cfg_row_y[4] = { 140.0f, 255.0f, 370.0f, 485.0f };
#define CFG_VALUE_X 645

static void render_personagens(Rb4Game *g)
{
    int i;
    if (!draw_screen_bg(g, pers_screens[lang_of(g)]))
        draw_screen_bg(g, pers_screens[RB4_LANG_PT]);
    for (i = 0; i < RB4_BALL_COUNT; i++) {
        char name[32];
        int idx;
        float cx = ball_cx[i % 4];
        float cy = ball_cy[i / 4];
        snprintf(name, sizeof(name), "rb4-bola-%d", i);
        idx = rb4_sprite_index(g, name);
        if (idx >= 0) {
            const Rb4Sprite *sp = &g->sprites[idx];
            /* Sprite 180x180 desenhado 1:1 centrado na grade. */
            blit(g, sp, cx - sp->w * 0.5f, cy - sp->h * 0.5f,
                 (float)sp->w, (float)sp->h);
        }
    }
    /* Bola ja escolhida: anel branco fino (v78, pedido do Lucas;
     * quando o cursor esta em
     * outra); cursor: circulo tracejado branco da referencia. */
    if (g->character != g->char_cursor)
        draw_ellipse_ring(g, ball_cx[g->character % 4],
                          ball_cy[g->character / 4], 74.0f, 74.0f,
                          0xFFFFFFFFu);
    /* v100: bola vermelha escolhida fica verde ao confirmar;
     * tracejado branco fica sempre (regra do Lucas). */
    greenify_ellipse(g, ball_cx[g->char_cursor % 4],
                     ball_cy[g->char_cursor / 4], 92.0f, 92.0f);
    {
        int idx = rb4_sprite_index(g, "rb4-selecao-tracejado");
        float cx = ball_cx[g->char_cursor % 4];
        float cy = ball_cy[g->char_cursor / 4];
        if (idx >= 0) {
            const Rb4Sprite *sp = &g->sprites[idx];
            blit(g, sp, cx - sp->w * 0.5f, cy - sp->h * 0.5f,
                 (float)sp->w, (float)sp->h);
        } else {
            draw_dashed_ring(g, cx, cy, 82.0f);
        }
    }
}

static void render_config(Rb4Game *g)
{
    /* Valores por idioma: [ligado, desligado, padrao, alternativo,
     * nome do idioma, bandeira]. ALTERNATIVO e igual em ES. */
    static const char *const cfg_values[RB4_LANG_COUNT][6] = {
        { "rb4-valor-ligado", "rb4-valor-desligado", "rb4-valor-padrao",
          "rb4-valor-alternativo", "rb4-valor-portugues",
          "rb4-bandeira-pt" },
        { "rb4-valor-activado", "rb4-valor-desactivado",
          "rb4-valor-estandar", "rb4-valor-alternativo",
          "rb4-valor-espanol", "rb4-bandeira-es" },
        { "rb4-valor-on", "rb4-valor-off", "rb4-valor-standard",
          "rb4-valor-alternative", "rb4-valor-english",
          "rb4-bandeira-en" }
    };
    const char *const *v = cfg_values[lang_of(g)];
    const char *values[4];
    int i, lang_value_w = 0;
    if (!draw_screen_bg(g, cfg_screens[lang_of(g)]))
        draw_screen_bg(g, cfg_screens[RB4_LANG_PT]);
    values[0] = g->music_on ? v[0] : v[1];
    values[1] = g->sound_on ? v[0] : v[1];
    values[2] = g->controls_alt ? v[3] : v[2];
    values[3] = v[4];
    for (i = 0; i < 4; i++) {
        int idx;
        if (i == g->config_cursor) {
            /* Destaque da linha selecionada. */
            blend_rect(g, 255, (int)cfg_row_y[i] - 46, 800, 92,
                       0xFFFFFFFFu, 65);
            fill_rect(g, 255, (int)cfg_row_y[i] - 46, 800, 5,
                      selection_color(g));
            fill_rect(g, 255, (int)cfg_row_y[i] + 41, 800, 5,
                      selection_color(g));
            /* Icone/texto vermelho da linha vira verde ao
             * confirmar; linhas do destaque ficam brancas. */
        }
        idx = rb4_sprite_index(g, values[i]);
        if (idx >= 0) {
            const Rb4Sprite *sp = &g->sprites[idx];
            /* Sprite de valor 84 de altura, base interna y=68:
             * y = linha - 42 poe a base em linha + 26 (rotulo). */
            blit(g, sp, (float)CFG_VALUE_X, cfg_row_y[i] - 42.0f,
                 (float)sp->w, (float)sp->h);
            if (i == 3) lang_value_w = sp->w;
        }
    }
    /* v100: verde DEPOIS do sprite do valor, senao o valor
     * vermelho era desenhado por cima do verde. */
    /* v105: elipse mais larga/alta (pontinha vermelha na 1a
     * letra do idioma); bandeira desenhada depois, preservada. */
    greenify_ellipse(g, 850.0f, cfg_row_y[g->confirm_cursor & 3],
                     225.0f, 52.0f);
    /* Bandeira do idioma escolhido, a direita do nome. */
    {
        int idx = rb4_sprite_index(g, v[5]);
        if (idx >= 0) {
            const Rb4Sprite *sp = &g->sprites[idx];
            blit(g, sp, (float)(CFG_VALUE_X + lang_value_w + 14),
                 cfg_row_y[3] + 7.0f - sp->h * 0.5f,
                 (float)sp->w, (float)sp->h);
        }
    }
    draw_credit(g); /* v75: credito so aqui */
}

/* Textos de pausa/fim por idioma (fonte bitmap 5x7). O %s e a letra
 * do botao conforme o esquema de controles (padrao/alternativo). */
typedef struct {
    const char *pause_title;
    const char *pause_hint;    /* %s = botao de voltar */
    const char *end_title;
    const char *end_stars;     /* %d/%d */
    const char *end_hint;      /* %s = botao de confirmar */
    const char *medal_names[4];
    const char *gameover_title;
    const char *gameover_hint; /* %s = botao de confirmar */
    const char *sel_locked;
    const char *sel_soon;
    const char *sel_hint;
} Rb4Texts;

static const Rb4Texts rb4_texts[RB4_LANG_COUNT] = {
    { "PAUSA", "START CONTINUA - RB REINICIA - %s FASES",
      "FASE CONCLU\xC3\x8D" "DA", "ESTRELAS %d/%d",
      "%s FASES - RB JOGAR DE NOVO",
      { "", "MEDALHA DE BRONZE", "MEDALHA DE PRATA", "MEDALHA DE OURO" },
      "FIM DO JOGO", "%s: TENTAR DE NOVO",
      "FASE BLOQUEADA", "EM BREVE!",
      "LB/RB MUNDO - %s JOGAR - %s MENU" },
    { "PAUSA", "START CONTIN\xC3\x9A" "A - RB REINICIA - %s NIVELES",
      "NIVEL COMPLETADO", "ESTRELLAS %d/%d",
      "%s NIVELES - RB JUGAR DE NUEVO",
      { "", "MEDALLA DE BRONCE", "MEDALLA DE PLATA", "MEDALLA DE ORO" },
      "FIN DEL JUEGO", "%s: REINTENTAR",
      "NIVEL BLOQUEADO", "\xC2\xA1PRONTO!",
      "LB/RB MUNDO - %s JUGAR - %s MEN\xC3\x9A" },
    { "PAUSED", "START RESUME - RB RESTART - %s LEVELS",
      "LEVEL COMPLETE", "STARS %d/%d",
      "%s LEVELS - RB PLAY AGAIN",
      { "", "BRONZE MEDAL", "SILVER MEDAL", "GOLD MEDAL" },
      "GAME OVER", "%s: TRY AGAIN",
      "LEVEL LOCKED", "COMING SOON!",
      "LB/RB WORLD - %s PLAY - %s MENU" }
};

/* Centros dos botoes do seletor (medidos nos assets gerados,
 * assets-v7/seletor-botoes.json) e diametro aproximado. */
static const float sel_btn[RB4_WORLD_COUNT][RB4_LEVELS_PER_WORLD][2] = {
    {
      {140,224},{395,224},{650,224},{906,224},{1161,224},
      {140,426},{395,426},{650,426},{906,426},{1161,426},
      {140,627},{395,627},{650,627},{906,627},{1161,627} },
    {
      {105,216},{364,216},{623,216},{882,216},{1142,216},
      {105,422},{364,422},{623,422},{882,422},{1142,421},
      {105,626},{364,626},{623,626},{882,626},{1142,626} },
    {
      {70,229},{346,229},{614,229},{882,229},{1149,229},
      {70,422},{346,423},{614,422},{882,422},{1148,422},
      {70,616},{346,616},{614,616},{882,616},{1148,616} },
    {
      {104,229},{370,229},{638,229},{906,229},{1173,229},
      {104,422},{370,423},{638,422},{906,422},{1172,422},
      {104,616},{370,616},{638,616},{906,616},{1172,616} },
    {
      {104,229},{370,229},{638,229},{906,229},{1173,229},
      {104,422},{370,423},{638,422},{906,422},{1172,422},
      {104,616},{370,616},{638,616},{906,616},{1172,616} }
};
#define SEL_BTN_D 114.0f


/* v98: cromo do seletor (setas, pontinhos) com primitivas;
 * sem sprite/IO novo. v123: trofeu decorativo removido
 * (Lucas nao pediu). v149: botao voltar do canto inferior
 * esquerdo removido a pedido do Lucas (nao tem no
 * original); B continua voltando. */
static void draw_selector_chrome(Rb4Game *g)
{
    int i, k;
    /* Setas laterais (LB/RB): chevron branco, sombra vermelha. */
    for (k = 0; k < 2; k++) {
        int cx = k ? 1232 : 48;
        int dir = k ? 1 : -1;
        int pass;
        for (pass = 0; pass < 2; pass++) {
            uint32_t col = pass ? 0xFFFFFFFFu : 0xFFD8232Au;
            int ox = pass ? 0 : 3 * dir, oy = pass ? 0 : 3;
            for (i = 0; i < 64; i++) {
                int x = cx + ox + dir * ((i < 32 ? i : 63 - i) / 2 - 15); /* v101 chevron continuo */
                fill_rect(g, x, 360 - 32 + i + oy, 9, 2, col);
            }
        }
    }
    /* Pontinhos de mundo. */
    for (i = 0; i < RB4_WORLD_COUNT; i++) {
        float cx = 640.0f + (float)(i - 2) * 46.0f;
        draw_disc(g, cx, 706.0f, 7.0f, 0xFFFFFFFFu);
        draw_disc(g, cx, 706.0f, 5.0f,
                  i == g->selector_world ? 0xFFD8232Au : 0xFF9AA3ADu);
    }
}
static void render_selector(Rb4Game *g)
{
    static const char *const suf[RB4_LANG_COUNT] = { "pt", "es", "en" };
    const Rb4Texts *tx = &rb4_texts[lang_of(g)];
    char name[48], buf[96];
    int i, idx;
    ensure_selector_screen(g);
    snprintf(name, sizeof(name), "rb4-seletor-m%d-%s",
             g->selector_world + 1, suf[lang_of(g)]);
    if (!draw_screen_bg(g, name)) { /* v131 fallback PT */
        snprintf(name, sizeof(name), "rb4-seletor-m%d-pt",
                 g->selector_world + 1);
        draw_screen_bg(g, name);
    }
    draw_selector_chrome(g);
    for (i = 0; i < RB4_LEVELS_PER_WORLD; i++) {
        int level = g->selector_world * RB4_LEVELS_PER_WORLD + i + 1;
        float cx = sel_btn[g->selector_world][i][0];
        float cy = sel_btn[g->selector_world][i][1];
        if (!rb4_level_unlocked(g, level)) {
            idx = rb4_sprite_index(g, "rb4-botao-bloqueado");
            if (idx >= 0) {
                /* Botoes sao elipses leves (esticamento): cobre tudo.
                 * v155: mundo 3 tem centros em x=70; cadeado
                 * mais largo cobre o filete vermelho. */
                float lw = SEL_BTN_D +
                    (g->selector_world == 2 ? 30.0f : 10.0f);
                blit(g, &g->sprites[idx], cx - lw * 0.5f,
                     cy - (SEL_BTN_D + 24.0f) * 0.5f,
                     lw, SEL_BTN_D + 24.0f);
            }
        }
    }
    {
        float cx = sel_btn[g->selector_world][g->selector_cursor][0];
        float cy = sel_btn[g->selector_world][g->selector_cursor][1];
        greenify_ellipse(g, cx, cy, SEL_BTN_D * 0.5f + 4.0f,
                         SEL_BTN_D * 0.5f + 10.0f);
        draw_ellipse_ring(g, cx, cy, SEL_BTN_D * 0.5f + 8.0f,
                          SEL_BTN_D * 0.5f + 8.0f, selection_color(g));
        draw_ellipse_ring(g, cx, cy, SEL_BTN_D * 0.5f + 15.0f,
                          SEL_BTN_D * 0.5f + 15.0f, selection_color(g));
    }
    /* Medalhas por cima do anel do cursor, ao lado do botao. */
    for (i = 0; i < RB4_LEVELS_PER_WORLD; i++) {
        int level = g->selector_world * RB4_LEVELS_PER_WORLD + i + 1;
        if (g->medals[level - 1] > 0)
            draw_medal(g, g->medals[level - 1],
                       sel_btn[g->selector_world][i][0] + 46.0f,
                       sel_btn[g->selector_world][i][1] + 42.0f, 40.0f);
    }
    if (g->selector_notice != 0) {
        const char *msg = g->selector_notice == 1 ? tx->sel_locked
                                                  : tx->sel_soon;
        int w = text_width(msg, 4) + 56;
        /* v118: vao entre 2a/3a fileiras (618 cobria o
         * botao central e o anel da fileira de baixo).
         * v119: centrado no vao dos mundos 3-5 (494-544). */
        blend_rect(g, RB4_SCREEN_W / 2 - w / 2, 493, w, 50,
                   0xFF1A2A3Au, 215);
        draw_text_centered(g, RB4_SCREEN_W / 2, 507, msg, 4,
                           0xFFFFFFFFu);
    } /* v100: sem dica de texto (original nao tem; colidia) */
}

/* v78: wipe preto com borda suave (~140 px, como no video).
 * cover_x = fronteira; esquerda dela e preto no fechamento e
 * revelado na abertura (invertido=1). So a faixa da borda mistura
 * por pixel; o resto e fill_rect. */
static void draw_wipe(Rb4Game *g, float cover_x, int invertido)
{
    const int feather = 140;
    int edge = (int)(cover_x + 0.5f);
    int x, y;
    if (!invertido) {
        if (edge > 0) fill_rect(g, 0, 0, edge, RB4_SCREEN_H,
                                0xFF000000u);
        for (x = edge; x < edge + feather && x < RB4_SCREEN_W; x++) {
            int alpha = 255 - (x - edge) * 255 / feather;
            if (x >= 0)
                blend_rect(g, x, 0, 1, RB4_SCREEN_H, 0xFF000000u,
                           alpha);
        }
    } else {
        if (edge < RB4_SCREEN_W)
            fill_rect(g, edge, 0, RB4_SCREEN_W - edge,
                      RB4_SCREEN_H, 0xFF000000u);
        for (x = edge - feather; x < edge; x++) {
            int alpha = (x - (edge - feather)) * 255 / feather;
            if (x >= 0 && x < RB4_SCREEN_W)
                blend_rect(g, x, 0, 1, RB4_SCREEN_H, 0xFF000000u,
                           alpha);
        }
    }
    (void)y;
}

/* v188/v189: titulo de nivel com a fonte original titles.fnt
 * (Shark Soft Bites), glifos do
 * atlas titles.png em rb4_titulo.inc. Antes era a fonte
 * generica branca sem contorno, com o acento solto.
 * Texto igual ao Localized original: "NIVEL %02d" com
 * acento no PT, "NIVEL %02d" ES, "LEVEL %02d" EN.
 * v189: Lucas corrigiu que no original nao tem borda
 * vermelha, e so branco -- pixels de contorno (bit 4)
 * nao sao desenhados, so o miolo branco. */
#include "rb4_titulo.inc"

static const Rb4TituloGlyph *titulo_glyph(int id)
{
    int i;
    for (i = 0; i < RB4_TITULO_GLYPH_COUNT; i++)
        if (rb4_titulo_glyphs[i].id == id)
            return &rb4_titulo_glyphs[i];
    return NULL;
}

static void draw_level_title(Rb4Game *g)
{
    static const int nome_pt[5] = { 'N', 205, 'V', 'E', 'L' };
    static const int nome_es[5] = { 'N', 'I', 'V', 'E', 'L' };
    static const int nome_en[5] = { 'L', 'E', 'V', 'E', 'L' };
    const int *nome = lang_of(g) == RB4_LANG_EN ? nome_en
                      : lang_of(g) == RB4_LANG_ES ? nome_es
                      : nome_pt;
    int ids[8], i, alpha = 255, total = 0;
    const float escala = 0.85f;
    float pen;
    if (g->level_title_t <= 0.0f) return;
    if (g->level_title_t < 0.3f)
        alpha = (int)(g->level_title_t / 0.3f * 255.0f);
    for (i = 0; i < 5; i++) ids[i] = nome[i];
    ids[5] = ' ';
    ids[6] = '0' + (g->current_level / 10) % 10;
    ids[7] = '0' + g->current_level % 10;
    for (i = 0; i < 8; i++) {
        const Rb4TituloGlyph *gl = titulo_glyph(ids[i]);
        if (gl) total += gl->adv;
    }
    pen = (RB4_SCREEN_W - total * escala) * 0.5f;
    for (i = 0; i < 8; i++) {
        const Rb4TituloGlyph *gl = titulo_glyph(ids[i]);
        int dw, dh, x0, y0, gx, gy;
        if (!gl) continue;
        if (gl->px) {
            dw = (int)(gl->w * escala + 0.5f);
            dh = (int)(gl->h * escala + 0.5f);
            x0 = (int)(pen + gl->xoff * escala);
            /* yoff do .fnt e relativo ao topo da linha (base
             * 58, acentos negativos); topo da tela em 22. */
            y0 = 22 + (int)((gl->yoff + 9) * escala);
            for (gy = 0; gy < dh; gy++) {
                int sy = gy * gl->h / dh, yy = y0 + gy;
                if (yy < 0 || yy >= RB4_SCREEN_H) continue;
                for (gx = 0; gx < dw; gx++) {
                    int sx = gx * gl->w / dw, xx = x0 + gx;
                    unsigned int v = gl->px[sy * gl->w + sx];
                    unsigned int a = (v & 0x0Fu) * 17u *
                                     (unsigned int)alpha / 255u;
                    uint32_t rgb = 0x00FFFFFFu;
                    if (!a || (v & 0x10u) ||
                        xx < 0 || xx >= RB4_SCREEN_W)
                        continue;
                    if (a >= 250u)
                        g->fb[(size_t)yy * RB4_FB_W + xx] =
                            0xFF000000u | rgb;
                    else
                        g->fb[(size_t)yy * RB4_FB_W + xx] =
                            blend_px(g->fb[(size_t)yy * RB4_FB_W + xx],
                                     (a << 24) | rgb);
                }
            }
        }
        pen += gl->adv * escala;
    }
}

void rb4_render(Rb4Game *g)
{
    char buf[96];
    const Rb4Texts *tx = &rb4_texts[lang_of(g)];
    /* v158: reload das telas de menu so nos estados que as
     * desenham; no gameplay/seletor elas ficam liberadas
     * (sem IO nem pico de 10.800 KiB no meio do jogo). */
    if ((g->state == RB4_STATE_MENU ||
         g->state == RB4_STATE_PERSONAGENS ||
         g->state == RB4_STATE_CONFIG) &&
        lang_of(g) != g->screens_language) {
        /* v158: tela do seletor nao coexiste com o reload
         * das telas de menu (pico seletor+menu). */
        release_selector_screen(g);
        reload_screens(g);
    }
    /* v126: marcador de falha do seletor limpa fora dele,
     * para retentar uma vez ao reentrar (nao por quadro). */
    if (g->state != RB4_STATE_SELETOR &&
        g->selector_world_loaded <= -2)
        g->selector_world_loaded = -1;
    switch (g->state) {
    case RB4_STATE_MENU:
        render_menu(g);
        break;
    case RB4_STATE_PERSONAGENS:
        render_personagens(g);
        break;
    case RB4_STATE_CONFIG:
        render_config(g);
        break;
    case RB4_STATE_SELETOR:
        render_selector(g);
        break;
    case RB4_STATE_CENA:
        cena_render(g);
        break;
    case RB4_STATE_JOGANDO:
        render_gameplay(g);
        draw_level_title(g);
        if (g->transition_reveal_t > 0.0f) {
            float p = 1.0f - g->transition_reveal_t /
                          RB4_TRANSITION_WIPE_IN_S;
            draw_wipe(g, p * (float)(RB4_SCREEN_W + 140), 1);
        }
        break;
    case RB4_STATE_PAUSA: {
        /* Pausa igual ao original: fundo escurecido e a fileira
         * de botoes vermelhos (continuar, reiniciar, fases, som)
         * recortados do Level.plist original. Sem texto inventado;
         * o anel marca o botao selecionado. */
        static const char *const nomes[4] = {
            "rb4-pause-resume", "rb4-pause-reset", "rb4-pause-exit",
            NULL };
        int i;
        /* v230 (Lucas): sem tela preta na pausa; a fase fica
         * visivel atras dos botoes, sem escurecer. */
        render_gameplay(g);
        for (i = 0; i < 4; i++) {
            const char *nome = i == 3
                ? (g->sound_on ? "rb4-pause-sound-on"
                               : "rb4-pause-sound-off")
                : nomes[i];
            int idx = rb4_sprite_index(g, nome);
            float cx = RB4_SCREEN_W / 2.0f + (i - 1.5f) * 190.0f;
            float cy = RB4_SCREEN_H / 2.0f;
            if (idx >= 0) {
                const Rb4Sprite *sp = &g->sprites[idx];
                float dw = 150.0f, dh = dw * sp->h / sp->w;
                blit(g, sp, cx - dw / 2.0f, cy - dh / 2.0f, dw, dh);
            }
            if (i == g->confirm_cursor)
                greenify_ellipse(g, cx, cy, 78.0f, 78.0f);
            if (i == g->pause_cursor) {
                draw_ellipse_ring(g, cx, cy, 86.0f, 86.0f, selection_color(g));
                draw_ellipse_ring(g, cx, cy, 93.0f, 93.0f, selection_color(g));
            }
        }
        break;
    }
    case RB4_STATE_FIM:
        if (g->transition_stage == 1) {
            fill_rect(g, 0, 0, RB4_SCREEN_W, RB4_SCREEN_H,
                       0xFF000000u);
        } else {
            float p = g->flag_anim / RB4_TRANSITION_WIPE_OUT_S;
            render_gameplay(g);
            draw_wipe(g, p * (float)(RB4_SCREEN_W + 140) - 140.0f,
                      0);
        }
        break;
    case RB4_STATE_GAMEOVER:
        render_gameplay(g);
        blend_rect(g, 0, 0, RB4_SCREEN_W, RB4_SCREEN_H, 0xFF000000u, 150);
        draw_text_centered(g, RB4_SCREEN_W / 2, 300, tx->gameover_title,
                           7, 0xFFFFFFFFu);
        snprintf(buf, sizeof(buf), tx->gameover_hint,
                 g->controls_alt ? "B" : "A");
        draw_text_centered(g, RB4_SCREEN_W / 2, 400, buf, 3,
                           0xFFFFFFFFu);
        break;
    }
}
