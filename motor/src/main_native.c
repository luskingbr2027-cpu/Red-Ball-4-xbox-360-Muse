/*
 * main_native.c - Harness nativo: gera frames de prova (PNG) e benchmark.
 * Todos os PNGs sao 1280x720 nativos (RB4_FB_W x RB4_FB_H), sem escala.
 * Uso:
 *   ./rb4_native provas  <base_dir> <dir_saida>
 *   ./rb4_native fases   <base_dir> <dir_saida>  (inicio/meio/fim x75)
 *   ./rb4_native folha   <base_dir> <dir_saida> [fase_ini fase_fim]
 *                        (spawn de cada fase -> faseNN-inicio.png)
 *   ./rb4_native seletor <base_dir> <mundo 1-5> <saida.png>
 *   ./rb4_native camera  <base_dir> <fase> <cam_x> <cam_y> <saida.png>
 *   ./rb4_native camera  <base_dir> <fase> <cam_x> <cam_y> <dir> <nome.png>
 *                        (forma antiga, mantida)
 *   ./rb4_native cena    <base_dir> <nome> <segundos> <saida.png>
 *                        nome: intro1 boss1 boss2 boss3 intro4 boss4
 *                              intro5 boss5 (ou id 0-7)
 *   ./rb4_native pedra3  <base_dir> <dir_saida>
 *   ./rb4_native prancha2 <base_dir> <dir_saida>
 *   ./rb4_native bench   <base_dir>
 */
#define _POSIX_C_SOURCE 199309L
#include "rb4.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static int write_png(const char *path, const uint32_t *fb, int w, int h)
{
    FILE *f = fopen(path, "wb");
    unsigned char *raw, *comp;
    uLong raw_len, comp_len;
    int y;
    if (!f) return -1;
    raw_len = (uLong)h * (1 + (uLong)w * 3);
    raw = (unsigned char *)malloc(raw_len);
    if (!raw) { fclose(f); return -1; }
    for (y = 0; y < h; y++) {
        unsigned char *row = raw + (size_t)y * (1 + (size_t)w * 3);
        int x;
        row[0] = 0; /* filtro none */
        for (x = 0; x < w; x++) {
            uint32_t p = fb[y * w + x];
            row[1 + x * 3 + 0] = (unsigned char)(p >> 16);
            row[1 + x * 3 + 1] = (unsigned char)(p >> 8);
            row[1 + x * 3 + 2] = (unsigned char)p;
        }
    }
    comp_len = compressBound(raw_len);
    comp = (unsigned char *)malloc(comp_len);
    if (!comp || compress2(comp, &comp_len, raw, raw_len, 6) != Z_OK) {
        free(raw); free(comp); fclose(f);
        return -1;
    }
    free(raw);

    {
        static const unsigned char sig[8] =
            { 137, 80, 78, 71, 13, 10, 26, 10 };
        unsigned char ihdr[13];
        fwrite(sig, 1, 8, f);
        ihdr[0] = (unsigned char)(w >> 24); ihdr[1] = (unsigned char)(w >> 16);
        ihdr[2] = (unsigned char)(w >> 8);  ihdr[3] = (unsigned char)w;
        ihdr[4] = (unsigned char)(h >> 24); ihdr[5] = (unsigned char)(h >> 16);
        ihdr[6] = (unsigned char)(h >> 8);  ihdr[7] = (unsigned char)h;
        ihdr[8] = 8;  /* bit depth */
        ihdr[9] = 2;  /* RGB */
        ihdr[10] = ihdr[11] = ihdr[12] = 0;
        /* chunk IHDR */
        {
            unsigned char lenb[4] = { 0, 0, 0, 13 };
            uLong crc = crc32(0L, (const unsigned char *)"IHDR", 4);
            crc = crc32(crc, ihdr, 13);
            fwrite(lenb, 1, 4, f);
            fwrite("IHDR", 1, 4, f);
            fwrite(ihdr, 1, 13, f);
            lenb[0] = (unsigned char)(crc >> 24);
            lenb[1] = (unsigned char)(crc >> 16);
            lenb[2] = (unsigned char)(crc >> 8);
            lenb[3] = (unsigned char)crc;
            fwrite(lenb, 1, 4, f);
        }
        /* chunk IDAT */
        {
            unsigned char lenb[4];
            uLong crc = crc32(0L, (const unsigned char *)"IDAT", 4);
            crc = crc32(crc, comp, comp_len);
            lenb[0] = (unsigned char)(comp_len >> 24);
            lenb[1] = (unsigned char)(comp_len >> 16);
            lenb[2] = (unsigned char)(comp_len >> 8);
            lenb[3] = (unsigned char)comp_len;
            fwrite(lenb, 1, 4, f);
            fwrite("IDAT", 1, 4, f);
            fwrite(comp, 1, comp_len, f);
            lenb[0] = (unsigned char)(crc >> 24);
            lenb[1] = (unsigned char)(crc >> 16);
            lenb[2] = (unsigned char)(crc >> 8);
            lenb[3] = (unsigned char)crc;
            fwrite(lenb, 1, 4, f);
        }
        /* chunk IEND */
        {
            unsigned char tail[12] = { 0, 0, 0, 0, 'I', 'E', 'N', 'D',
                                       0xAE, 0x42, 0x60, 0x82 };
            fwrite(tail, 1, 12, f);
        }
    }
    free(comp);
    fclose(f);
    return 0;
}

static Rb4Input zero_input(void)
{
    Rb4Input in;
    memset(&in, 0, sizeof(in));
    return in;
}

static int save_frame_path(Rb4Game *g, const char *path)
{
    rb4_render(g);
    if (write_png(path, g->fb, RB4_FB_W, RB4_FB_H) != 0) {
        fprintf(stderr, "falha ao escrever %s\n", path);
        return -1;
    }
    printf("prova: %s\n", path);
    fflush(stdout);
    return 0;
}

static int save_frame(Rb4Game *g, const char *dir, const char *name)
{
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    return save_frame_path(g, path);
}


/* Provas visuais das 75 fases (v71): inicio, meio e fim/chefe. */
static int provas_fases(Rb4Game *g, const char *dir)
{
    Rb4Input in = zero_input();
    int lv, rc = 0;
    for (lv = 1; lv <= RB4_LEVEL_COUNT; lv++) {
        char name[128];
        float spots[3];
        const char *tags[3] = { "inicio", "meio", "fim" };
        int k, i;
        g->current_level = lv;
        if (rb4_load_level(g, lv) != 0) {
            fprintf(stderr, "fase %d nao carregou\n", lv);
            rc = 1;
            continue;
        }
        rb4_start_level(g);
        spots[0] = g->level.spawn_x;
        spots[1] = g->level.width * 0.5f;
        spots[2] = g->level.boss.present ? g->level.boss.x - 420.0f
                                         : g->level.goal_x - 420.0f;
        for (k = 0; k < 3; k++) {
            g->state = RB4_STATE_JOGANDO;
            g->lives = 3;
            g->px = spots[k];
            {
                float surf;
                g->py = rb4_terrain_surface_y(g, spots[k], -2000.0f,
                                              g->level.height + 400.0f,
                                              &surf)
                            ? surf - 80.0f
                            : 260.0f;
            }
            g->cam_y = g->py - 400.0f;
            if (g->cam_y < 0.0f) g->cam_y = 0.0f;
            if (g->cam_y > g->level.height - 720.0f)
                g->cam_y = g->level.height - 720.0f;
            g->vx = 0.0f;
            g->vy = 0.0f;
            g->invuln_t = 0.0f;
            for (i = 0; i < 50; i++)
                rb4_step(g, &in, RB4_FIXED_DT);
            snprintf(name, sizeof(name), "fase%02d-%s.png", lv, tags[k]);
            rc |= save_frame(g, dir, name);
        }
    }
    return rc;
}


/* Prova de uma fase com camera livre (enquadramento arbitrario):
 * camera <base> <fase> <cam_x> <cam_y> <saida.png>
 * camera <base> <fase> <cam_x> <cam_y> <dir> <nome.png> (antiga) */
static int prova_camera(Rb4Game *g, int lv, float cam_x, float cam_y,
                        const char *path)
{
    if (lv < 1 || lv > RB4_LEVEL_COUNT) {
        fprintf(stderr, "camera: fase %d fora de 1..%d\n",
                lv, RB4_LEVEL_COUNT);
        return 1;
    }
    g->current_level = lv;
    if (rb4_load_level(g, lv) != 0) {
        fprintf(stderr, "camera: fase %d nao carregou\n", lv);
        return 1;
    }
    rb4_start_level(g);
    g->state = RB4_STATE_JOGANDO;
    g->lives = 3;
    /* Sem HUD: a faixa costurada repetia os coracoes a cada
     * segmento de camera (Lucas, v19: "montes de coracoes"). */
    g->hide_hud = 1;
    g->cam_x = cam_x;
    g->cam_y = cam_y;
    printf("camera: fase %d cam=(%.0f,%.0f) spawn=(%.0f,%.0f) "
           "mundo=%.0fx%.0f\n", lv, cam_x, cam_y,
           g->level.spawn_x, g->level.spawn_y,
           g->level.width, g->level.height);
    return save_frame_path(g, path);
}

/* v71: seletor de um mundo especifico (1..5), tudo liberado e sem
 * medalhas, cursor na primeira fase do mundo: e a tela que o Lucas
 * ve na versao de testes. Nao toca em save nenhum (so campos em RAM).
 * Uso: seletor <base> <mundo 1-5> <saida.png> */
static int prova_seletor(Rb4Game *g, int mundo, const char *path)
{
    if (mundo < 1 || mundo > RB4_WORLD_COUNT) {
        fprintf(stderr, "seletor: mundo %d fora de 1..%d\n",
                mundo, RB4_WORLD_COUNT);
        return 1;
    }
    g->language = RB4_LANG_PT;
    g->unlocked_levels = RB4_LEVEL_COUNT;
    memset(g->medals, 0, sizeof(g->medals));
    g->state = RB4_STATE_SELETOR;
    g->selector_world = mundo - 1;
    g->selector_cursor = 0;
    g->selector_notice = 0;
    g->selector_notice_t = 0.0f;
    /* Um passo sem entrada: deixa o estado assentar (aviso etc.)
     * sem mover o cursor. */
    {
        Rb4Input in = zero_input();
        rb4_step(g, &in, RB4_FIXED_DT);
    }
    if (g->state != RB4_STATE_SELETOR ||
        g->selector_world != mundo - 1) {
        fprintf(stderr, "seletor: estado inesperado apos passo "
                "(state=%d mundo=%d)\n",
                (int)g->state, g->selector_world + 1);
        return 1;
    }
    return save_frame_path(g, path);
}

/* v71: folha de contato (fonte): inicio (spawn) de cada fase em PNG
 * individual faseNN-inicio.png, com HUD, como o jogador ve ao entrar.
 * 30 passos sem entrada para a bola assentar no spawn; se ela cair,
 * atravessar o chao ou a fase nao carregar, isso aparece na prova /
 * no log (e o retorno e != 0), em vez de ser escondido.
 * Uso: folha <base> <dir> [fase_ini fase_fim]  (padrao 1..75) */
static int prova_folha(Rb4Game *g, const char *dir, int ini, int fim)
{
    Rb4Input in = zero_input();
    int lv, rc = 0;
    if (ini < 1) ini = 1;
    if (fim > RB4_LEVEL_COUNT) fim = RB4_LEVEL_COUNT;
    if (ini > fim) {
        fprintf(stderr, "folha: intervalo vazio %d..%d\n", ini, fim);
        return 1;
    }
    for (lv = ini; lv <= fim; lv++) {
        char name[128];
        int i;
        g->current_level = lv;
        if (rb4_load_level(g, lv) != 0) {
            fprintf(stderr, "folha: fase %d nao carregou\n", lv);
            rc = 1;
            continue;
        }
        rb4_start_level(g);
        g->state = RB4_STATE_JOGANDO;
        g->lives = 3;
        g->hide_hud = 0;
        g->invuln_t = 0.0f;
        for (i = 0; i < 30; i++)
            rb4_step(g, &in, RB4_FIXED_DT);
        printf("folha: fase %02d spawn=(%.0f,%.0f) pos=(%.0f,%.0f) "
               "cam=(%.0f,%.0f) state=%d vidas=%d\n",
               lv, g->level.spawn_x, g->level.spawn_y, g->px, g->py,
               g->cam_x, g->cam_y, (int)g->state, g->lives);
        fflush(stdout);
        if (g->state != RB4_STATE_JOGANDO) {
            fprintf(stderr, "folha: fase %d saiu de JOGANDO no spawn "
                    "(state=%d)\n", lv, (int)g->state);
            rc = 1;
        }
        snprintf(name, sizeof(name), "fase%02d-inicio.png", lv);
        if (save_frame(g, dir, name) != 0) rc = 1;
    }
    return rc;
}

/* v71: quadro de cena em <segundos>. Nao ha API publica para abrir
 * cena pelo nome (o arquivo .mjpeg so e aberto dentro do nucleo),
 * entao a prova dispara a cena pelo caminho real do jogo:
 *  - intro1/intro4/intro5: confirmar a fase 1/46/61 no seletor com
 *    scenes_seen zerado;
 *  - boss1..boss5: pisada final no chefe das fases 15/30/45/60/75
 *    (hp forcado a 1 e jogador posicionado caindo sobre o chefe;
 *    e prova visual, nao travessia).
 * Depois avanca <segundos> em passos fixos sem entrada (sem pular a
 * cena). Se a cena terminar antes, avisa e retorna != 0, mas ainda
 * grava o quadro final para inspecao.
 * Uso: cena <base> <nome> <segundos> <saida.png> */
static const char *const cena_prova_nomes[8] = {
    "intro1", "boss1", "boss2", "boss3",
    "intro4", "boss4", "intro5", "boss5"
};
/* fase que dispara cada cena (intro: entrar; boss: vencer o chefe) */
static const int cena_prova_fase[8] = { 1, 15, 30, 45, 46, 60, 61, 75 };

static int prova_cena(Rb4Game *g, const char *nome, double segundos,
                      const char *path)
{
    Rb4Input in = zero_input();
    int id = -1, i, steps, rc = 0;
    for (i = 0; i < 8; i++)
        if (strcmp(nome, cena_prova_nomes[i]) == 0) id = i;
    if (id < 0 && nome[0] >= '0' && nome[0] <= '7' && nome[1] == '\0')
        id = nome[0] - '0';
    if (id < 0) {
        fprintf(stderr, "cena: nome '%s' desconhecido; use intro1 "
                "boss1 boss2 boss3 intro4 boss4 intro5 boss5 "
                "(ou id 0-7)\n", nome);
        return 1;
    }
    if (segundos < 0.0) segundos = 0.0;

    if (id == 0 || id == 4 || id == 6) {
        /* Intro: seletor -> confirmar a primeira fase do mundo. */
        int level = cena_prova_fase[id];
        g->language = RB4_LANG_PT;
        g->unlocked_levels = RB4_LEVEL_COUNT;
        g->scenes_seen = 0;
        g->state = RB4_STATE_SELETOR;
        g->selector_world = (level - 1) / RB4_LEVELS_PER_WORLD;
        g->selector_cursor = (level - 1) % RB4_LEVELS_PER_WORLD;
        g->selector_notice = 0;
        in.confirm_pressed = 1;
        rb4_step(g, &in, RB4_FIXED_DT);
        in = zero_input();
    } else {
        /* Derrota de chefe: pisada final forcada. */
        int level = cena_prova_fase[id];
        g->current_level = level;
        if (rb4_load_level(g, level) != 0) {
            fprintf(stderr, "cena %s: fase %d nao carregou\n",
                    cena_prova_nomes[id], level);
            return 1;
        }
        rb4_start_level(g);
        g->state = RB4_STATE_JOGANDO;
        g->lives = 3;
        if (!g->level.boss.present) {
            fprintf(stderr, "cena %s: fase %d sem chefe presente "
                    "(boss.present=0); nao da para disparar\n",
                    cena_prova_nomes[id], level);
            return 1;
        }
        g->level.boss.hp = 1;
        g->level.boss.hurt_t = 0.0f;
        g->level.boss.defeated = 0;
        g->level.boss.speed = 0.0f;
        g->level.boss.state = 2;
        g->level.boss.state_t = 0.0f;
        g->boss_intro_t = 0;
        printf("cena %s: chefe fase %d pos=(%.0f,%.0f) tam=%.0fx%.0f "
               "hp_forcado=%d\n", cena_prova_nomes[id], level,
               g->level.boss.x, g->level.boss.y,
               g->level.boss.w, g->level.boss.h, g->level.boss.hp);
        /* Tentativas de pisada: solta a bola 180px acima do chefe e
         * deixa cair de verdade (reposicionar a cada passo zerava a
         * queda antes do teste de pisada vy>70 do nucleo). */
        for (i = 0; i < 30 && g->state != RB4_STATE_CENA; i++) {
            int j;
            g->px = g->level.boss.x;
            g->py = g->level.boss.y - g->level.boss.h * 0.5f -
                    g->level.player_radius - 180.0f;
            g->vx = 0.0f;
            g->vy = 0.0f;
            g->invuln_t = 0.0f;
            g->lives = 3;
            g->level.boss.hurt_t = 0.0f;
            if (g->level.boss.hp > 1) g->level.boss.hp = 1;
            for (j = 0; j < 90 && g->state == RB4_STATE_JOGANDO; j++) {
                rb4_step(g, &in, RB4_FIXED_DT);
                if (g->grounded || g->py > g->level.boss.y + 40.0f)
                    break;
            }
            if (g->state != RB4_STATE_JOGANDO &&
                g->state != RB4_STATE_CENA) {
                /* Morreu na tentativa (ex.: chefe espinhoso): volta
                 * para JOGANDO e tenta de novo. */
                g->state = RB4_STATE_JOGANDO;
                g->lives = 3;
            }
        }
        if (g->state != RB4_STATE_CENA)
            fprintf(stderr, "cena %s: pisada nao disparou; chefe "
                    "pos=(%.0f,%.0f) hp=%d derrotado=%d jogador="
                    "(%.0f,%.0f) vidas=%d\n",
                    cena_prova_nomes[id], g->level.boss.x,
                    g->level.boss.y, g->level.boss.hp,
                    g->level.boss.defeated, g->px, g->py, g->lives);
    }
    if (g->state != RB4_STATE_CENA) {
        fprintf(stderr, "cena %s: nao entrou em RB4_STATE_CENA "
                "(state=%d scene_id=%d)\n",
                cena_prova_nomes[id], (int)g->state, g->scene_id);
        return 1;
    }
    if (g->scene_id != id)
        fprintf(stderr, "cena: aviso: pediu %s (id %d), nucleo abriu "
                "scene_id=%d\n", cena_prova_nomes[id], id, g->scene_id);

    /* Avanca ate o instante pedido (minimo 1 passo: o primeiro
     * quadro so e decodificado no primeiro cena_step). */
    steps = (int)(segundos * 60.0 + 0.5);
    if (steps < 1) steps = 1;
    for (i = 0; i < steps; i++) {
        rb4_step(g, &in, RB4_FIXED_DT);
        if (g->state != RB4_STATE_CENA) {
            fprintf(stderr, "cena %s: terminou antes de %.2fs "
                    "(passo %d/%d, scene_t=%.2f)\n",
                    cena_prova_nomes[id], segundos, i + 1, steps,
                    g->scene_t);
            rc = 1;
            break;
        }
    }
    printf("cena: %s id=%d t=%.2fs scene_t=%.2f state=%d\n",
           cena_prova_nomes[id], g->scene_id, segundos, g->scene_t,
           (int)g->state);
    if (save_frame_path(g, path) != 0) rc = 1;
    return rc;
}

/* Sequencia da pedra da fase 3 (v33, pergunta do Lucas): o
 * caminho pretendido inteiro, sem teleporte — empurrando a
 * pedra ate a parede, subindo nela de pulo, de pe em cima dela
 * e ja no plato do checkpoint. Camera fixa, sem HUD.
 * Uso: pedra3 <base> <dir_saida> */
static int prova_pedra_fase3(Rb4Game *g, const char *dir)
{
    Rb4Input in;
    float r;
    int i, rc = 0, pulou = 0, em_cima = 0, foto_subindo = 0;
    g->current_level = 3;
    if (rb4_load_level(g, 3) != 0) return 1;
    rb4_start_level(g);
    g->state = RB4_STATE_JOGANDO;
    g->lives = 3;
    g->hide_hud = 1;
    g->level.enemies[0].alive = 0;
    g->level.enemies[1].alive = 0;
    g->invuln_t = 0.0f; /* sem piscar nas fotos da sequencia */
    r = g->level.player_radius;
    g->px = 1500.0f; g->py = 490.0f - r;
    g->vx = 0.0f; g->vy = 0.0f;
    /* 1. Empurrando a pedra para a parede. */
    in = zero_input(); in.axis = 1.0f;
    for (i = 0; i < 1200 && g->level.specials[0].x < 1830.0f; i++)
        rb4_step(g, &in, RB4_FIXED_DT);
    g->cam_x = 1100.0f; g->cam_y = 0.0f;
    rc |= save_frame(g, dir, "fase03-pedra-1-empurrando.png");
    for (i = 0; i < 1200 && g->level.specials[0].x < 1895.0f; i++)
        rb4_step(g, &in, RB4_FIXED_DT);
    /* Volta, corre e pula para cima da pedra. */
    in = zero_input(); in.axis = -1.0f;
    for (i = 0; i < 600 &&
         g->px > g->level.specials[0].x - 140.0f; i++)
        rb4_step(g, &in, RB4_FIXED_DT);
    in = zero_input();
    for (i = 0; i < 20; i++) rb4_step(g, &in, RB4_FIXED_DT);
    in = zero_input(); in.axis = 1.0f; in.jump_held = 1;
    for (i = 0; i < 900 && em_cima < 45; i++) {
        if (!pulou && g->grounded &&
            g->px >= g->level.specials[0].x - 100.0f) {
            in.jump_pressed = 1;
            pulou = 1;
        }
        rb4_step(g, &in, RB4_FIXED_DT);
        in.jump_pressed = 0;
        if (pulou && !foto_subindo &&
            g->px > g->level.specials[0].x - 55.0f &&
            g->py < g->level.specials[0].y - 60.5f) {
            /* 2. Subindo nela, no arco do pulo. */
            g->cam_x = 1100.0f; g->cam_y = 0.0f;
            rc |= save_frame(g, dir, "fase03-pedra-2-subindo.png");
            foto_subindo = 1;
        }
        if (g->grounded &&
            g->py - g->level.specials[0].y <
                -(60.5f + r) * 0.75f &&
            fabsf(g->px - g->level.specials[0].x) < 75.0f)
            em_cima++;
        else
            em_cima = 0;
    }
    if (!pulou || em_cima < 45) {
        fprintf(stderr, "pedra3: nao ficou em cima da pedra "
                "(px=%.0f py=%.0f pedra=%.0f)\n",
                g->px, g->py, g->level.specials[0].x);
        return 1;
    }
    /* 3. De pe em cima dela, sem escorregar. */
    in = zero_input();
    for (i = 0; i < 30; i++) rb4_step(g, &in, RB4_FIXED_DT);
    g->cam_x = 1100.0f; g->cam_y = 0.0f;
    rc |= save_frame(g, dir, "fase03-pedra-3-em-cima.png");
    /* 4. Dela para o plato, checkpoint ativado. */
    in = zero_input(); in.axis = 1.0f;
    in.jump_pressed = 1; in.jump_held = 1;
    for (i = 0; i < 600; i++) {
        rb4_step(g, &in, RB4_FIXED_DT);
        in.jump_pressed = 0;
        if (g->grounded && g->px > 2050.0f && g->py < 338.0f &&
            g->level.checkpoints[0].active)
            break;
    }
    if (!g->level.checkpoints[0].active) {
        fprintf(stderr, "pedra3: nao alcancou o plato/checkpoint "
                "(px=%.0f py=%.0f)\n", g->px, g->py);
        return 1;
    }
    g->cam_x = 1100.0f; g->cam_y = 0.0f;
    rc |= save_frame(g, dir, "fase03-pedra-4-plato.png");
    printf("pedra3: empurrou, subiu, ficou em cima e alcancou "
           "o plato (px=%.0f py=%.0f pedra=%.0f)\n",
           g->px, g->py, g->level.specials[0].x);
    return rc;
}

/* Sequencia da prancha movel da fase 2 (v36, foto do Lucas):
 * jogador preso embaixo da prancha caida, empurrando ela para
 * cima, saindo do canto e subindo a rampa ate o plato.
 * Uso: prancha2 <base> <dir_saida> */
static int prova_prancha_fase2(Rb4Game *g, const char *dir)
{
    Rb4Input in;
    Rb4Special *sp;
    float r;
    int i, rc = 0, saiu = 0, subiu = 0;
    g->current_level = 2;
    if (rb4_load_level(g, 2) != 0) return 1;
    rb4_start_level(g);
    g->state = RB4_STATE_JOGANDO;
    g->lives = 3;
    g->hide_hud = 1;
    g->level.enemies[0].alive = 0;
    g->invuln_t = 0.0f;
    r = g->level.player_radius;
    sp = &g->level.specials[0];
    /* Derruba o suporte e espera virar rampa. */
    g->px = sp->x - sp->w + sp->len - 30.0f;
    g->py = sp->y2 - 60.0f;
    g->vx = 200.0f; g->vy = 0.0f;
    in = zero_input();
    for (i = 0; i < 120; i++) rb4_step(g, &in, RB4_FIXED_DT);
    /* 1. Preso no canto da foto, embaixo da rampa. */
    g->px = 3260.0f; g->py = sp->y2 - r;
    g->vx = 0.0f; g->vy = 0.0f;
    for (i = 0; i < 10; i++) rb4_step(g, &in, RB4_FIXED_DT);
    g->cam_x = 2424.0f; g->cam_y = 0.0f;
    rc |= save_frame(g, dir, "fase02-prancha-1-preso.png");
    /* 2. Empurrando a construcao para cima. */
    in = zero_input(); in.axis = -1.0f;
    for (i = 0; i < 900 && sp->t > 0.45f; i++)
        rb4_step(g, &in, RB4_FIXED_DT);
    g->cam_x = 2424.0f; g->cam_y = 0.0f;
    rc |= save_frame(g, dir, "fase02-prancha-2-empurrando.png");
    /* 3. Saiu do canto. */
    for (i = 0; i < 900 && !saiu; i++) {
        rb4_step(g, &in, RB4_FIXED_DT);
        if (g->px < 3050.0f) saiu = 1;
    }
    if (!saiu) {
        fprintf(stderr, "prancha2: nao saiu do canto "
                "(px=%.0f t=%.2f)\n", g->px, sp->t);
        return 1;
    }
    g->cam_x = 2424.0f; g->cam_y = 0.0f;
    rc |= save_frame(g, dir, "fase02-prancha-3-saiu.png");
    /* Ela cai de volta; caminho normal sobe a rampa. */
    for (i = 0; i < 60; i++) rb4_step(g, &in, RB4_FIXED_DT);
    in = zero_input();
    for (i = 0; i < 180; i++) rb4_step(g, &in, RB4_FIXED_DT);
    g->px = 3050.0f; g->py = sp->y2 - r;
    g->vx = 0.0f; g->vy = 0.0f;
    in = zero_input(); in.axis = 1.0f;
    for (i = 0; i < 900 && !subiu; i++) {
        rb4_step(g, &in, RB4_FIXED_DT);
        if (g->px > sp->x + 30.0f && g->py < 400.0f) subiu = 1;
        if (g->state != RB4_STATE_JOGANDO) subiu = 1;
    }
    if (!subiu) {
        fprintf(stderr, "prancha2: nao subiu a rampa "
                "(px=%.0f py=%.0f)\n", g->px, g->py);
        return 1;
    }
    g->cam_x = 2424.0f; g->cam_y = 0.0f;
    rc |= save_frame(g, dir, "fase02-prancha-4-plato.png");
    printf("prancha2: preso, empurrou, saiu e subiu a rampa "
           "(px=%.0f py=%.0f)\n", g->px, g->py);
    return rc;
}

static int provas(Rb4Game *g, const char *dir)
{
    Rb4Input in = zero_input();
    int i, rc = 0;

    g->state = RB4_STATE_MENU;
    g->menu_sel = 1;
    rc |= save_frame(g, dir, "01-menu-inicio.png");
    g->menu_sel = 0;
    rc |= save_frame(g, dir, "02-menu-personagens.png");
    g->menu_sel = 2;
    rc |= save_frame(g, dir, "02b-menu-configuracoes.png");
    g->menu_sel = 1;
    g->state = RB4_STATE_PERSONAGENS;
    g->character = RB4_DEFAULT_CHARACTER;
    g->char_cursor = RB4_DEFAULT_CHARACTER;
    rc |= save_frame(g, dir, "03-personagens.png");
    g->char_cursor = 5;
    rc |= save_frame(g, dir, "03b-personagens-futebol.png");
    g->state = RB4_STATE_CONFIG;
    g->config_cursor = 0;
    g->music_on = 1; g->sound_on = 1; g->controls_alt = 0;
    rc |= save_frame(g, dir, "03c-configuracoes.png");
    g->config_cursor = 2; g->music_on = 0; g->controls_alt = 1;
    rc |= save_frame(g, dir, "03d-configuracoes-alternativo.png");
    g->music_on = 1; g->controls_alt = 0;

    /* Idiomas PT/ES/EN: menu, personagens, configuracoes (cursor na
     * linha do idioma, com bandeira), pausa e fim de fase. */
    {
        static const char *const suf[RB4_LANG_COUNT] = { "pt", "es", "en" };
        char name[64];
        int lang;
        for (lang = 0; lang < RB4_LANG_COUNT; lang++) {
            g->language = lang;
            g->state = RB4_STATE_MENU; g->menu_sel = 1;
            snprintf(name, sizeof(name), "11-menu-%s.png", suf[lang]);
            rc |= save_frame(g, dir, name);
            g->state = RB4_STATE_PERSONAGENS;
            g->character = RB4_DEFAULT_CHARACTER;
            g->char_cursor = RB4_DEFAULT_CHARACTER;
            snprintf(name, sizeof(name), "12-personagens-%s.png",
                     suf[lang]);
            rc |= save_frame(g, dir, name);
            g->state = RB4_STATE_CONFIG; g->config_cursor = 3;
            g->music_on = 1; g->sound_on = 1; g->controls_alt = 0;
            snprintf(name, sizeof(name), "13-config-%s.png", suf[lang]);
            rc |= save_frame(g, dir, name);
            rb4_start_level(g);
            g->state = RB4_STATE_PAUSA;
            snprintf(name, sizeof(name), "14-pausa-%s.png", suf[lang]);
            rc |= save_frame(g, dir, name);
            g->state = RB4_STATE_FIM; g->flag_anim = 1.0f;
            g->stars = 3; g->last_medal = RB4_MEDAL_SILVER;
            snprintf(name, sizeof(name), "15-fim-%s.png", suf[lang]);
            rc |= save_frame(g, dir, name);
        }
        g->language = RB4_LANG_PT;
    }

    rb4_start_level(g);
    for (i = 0; i < 90; i++) {
        in.axis = 1.0f;
        rb4_step(g, &in, RB4_FIXED_DT);
    }
    rc |= save_frame(g, dir, "04-gameplay-inicio.png");

    /* Gameplay com outra bola (futebol) e com a laranja. */
    g->character = 5;
    rb4_start_level(g);
    in = zero_input();
    for (i = 0; i < 90; i++) {
        in.axis = 1.0f;
        rb4_step(g, &in, RB4_FIXED_DT);
    }
    rc |= save_frame(g, dir, "04b-gameplay-bola-futebol.png");
    g->character = 7;
    rb4_start_level(g);
    in = zero_input();
    for (i = 0; i < 90; i++) {
        in.axis = 1.0f;
        rb4_step(g, &in, RB4_FIXED_DT);
    }
    rc |= save_frame(g, dir, "04c-gameplay-bola-laranja.png");
    g->character = RB4_DEFAULT_CHARACTER;

    /* Escadas/ponte */
    rb4_start_level(g);
    g->px = 2100.0f; g->py = 370.0f - g->level.player_radius;
    g->vx = g->vy = 0.0f;
    in = zero_input();
    for (i = 0; i < 30; i++) rb4_step(g, &in, RB4_FIXED_DT);
    rc |= save_frame(g, dir, "05-gameplay-escada.png");

    /* Ponte balancando com o jogador no meio */
    rb4_start_level(g);
    g->px = 2615.0f; g->py = 320.0f; g->vx = g->vy = 0.0f;
    in = zero_input();
    for (i = 0; i < 240; i++) rb4_step(g, &in, RB4_FIXED_DT);
    printf("ponte: deflexao=%.1f px base=%.1f grounded=%d\n",
           rb4_bridge_deflection(g, 2615.0f),
           g->py + g->level.player_radius, g->grounded);
    rc |= save_frame(g, dir, "05b-gameplay-ponte-balancando.png");
    /* Ponte na deflexao maxima da mola (12 + overshoot 3): prova de
     * deformacao continua, sem frestas/riscos brancos entre fatias. */
    g->bridge_y = 15.0f;
    rc |= save_frame(g, dir, "05c-ponte-deflexao-maxima.png");
    g->bridge_y = 0.0f;

    /* Ultima plataforma + caixa + estrela */
    rb4_start_level(g);
    g->px = 3300.0f; g->py = 200.0f; g->vx = g->vy = 0.0f;
    in = zero_input();
    for (i = 0; i < 180; i++) rb4_step(g, &in, RB4_FIXED_DT);
    printf("ultima plataforma: px=%.1f py=%.1f base=%.1f grounded=%d\n",
           g->px, g->py, g->py + g->level.player_radius, g->grounded);
    rc |= save_frame(g, dir, "06-gameplay-ultima-plataforma.png");

    /* Bandeira / fim */
    rb4_start_level(g);
    g->px = 3500.0f; g->py = 317.0f - g->level.player_radius;
    g->vx = g->vy = 0.0f;
    in = zero_input(); in.axis = 1.0f;
    for (i = 0; i < 300 && g->state == RB4_STATE_JOGANDO; i++)
        rb4_step(g, &in, RB4_FIXED_DT);
    in = zero_input();
    for (i = 0; i < 90; i++) rb4_step(g, &in, RB4_FIXED_DT);
    printf("fim: estado=%d flag_anim=%.2f estrelas=%d medalha=%d\n",
           (int)g->state, g->flag_anim, g->stars, g->last_medal);
    rc |= save_frame(g, dir, "07-fim-de-fase.png");

    /* v7/v8: HUD coracoes + medidor menor a direita, sem separacoes,
     * so a maior medalha atual (nenhuma/bronze/prata/ouro). */
    rb4_start_level(g);
    in = zero_input();
    for (i = 0; i < 60; i++) rb4_step(g, &in, RB4_FIXED_DT);
    g->stars = 1; g->lives = 3;
    rc |= save_frame(g, dir, "17-hud-sem-medalha.png");
    g->stars = 2;
    rc |= save_frame(g, dir, "17b-hud-bronze.png");
    g->stars = 3;
    rc |= save_frame(g, dir, "17c-hud-prata.png");
    g->stars = 4; g->lives = 2;
    rc |= save_frame(g, dir, "17-hud-coracoes-medidor.png");

    /* v7: construcao de madeira sem o retangulo de grama */
    rb4_start_level(g);
    g->px = 1850.0f; g->py = 505.0f; g->vx = g->vy = 0.0f;
    g->cam_x = 1400.0f;
    in = zero_input();
    for (i = 0; i < 30; i++) rb4_step(g, &in, RB4_FIXED_DT);
    g->cam_x = 1400.0f;
    rc |= save_frame(g, dir, "18-construcao-sem-grama.png");

    /* v7: seletor dos 3 mundos, bloqueadas e medalha ao lado */
    g->language = RB4_LANG_PT;
    g->unlocked_levels = 2;
    memset(g->medals, 0, sizeof(g->medals));
    g->medals[0] = RB4_MEDAL_GOLD;
    g->state = RB4_STATE_SELETOR;
    g->selector_world = 0; g->selector_cursor = 0;
    g->selector_notice = 0;
    rc |= save_frame(g, dir, "19-seletor-mundo1.png");
    g->selector_world = 1; g->selector_cursor = 7;
    rc |= save_frame(g, dir, "19b-seletor-mundo2.png");
    g->selector_world = 2; g->selector_cursor = 14;
    rc |= save_frame(g, dir, "19c-seletor-mundo3.png");
    g->selector_world = 0; g->selector_cursor = 2;
    g->selector_notice = 1;
    rc |= save_frame(g, dir, "19d-seletor-bloqueada.png");
    g->selector_notice = 0;
    return rc;
}

/* Simulacao da apresentacao (escala com gather + byte-swap por faixas
 * de 32 linhas + copia para o destino), para comparar o caminho antigo
 * (720p -> 1080p nativo) com o novo (640x360 -> superficie do kernel). */
static double bench_present(int sw, int sh, int dw, int dh, int frames)
{
    uint32_t *src = (uint32_t *)malloc((size_t)sw * sh * sizeof(uint32_t));
    uint32_t *dst = (uint32_t *)malloc((size_t)dw * dh * sizeof(uint32_t));
    uint32_t *band = (uint32_t *)malloc((size_t)32 * dw * sizeof(uint32_t));
    int *colmap = (int *)malloc((size_t)dw * sizeof(int));
    int *rowmap = (int *)malloc((size_t)dh * sizeof(int));
    double t0, t1;
    int i, x, y;
    volatile uint32_t sink = 0;
    for (i = 0; i < sw * sh; i++) src[i] = 0xFF000000u | (uint32_t)i;
    for (x = 0; x < dw; x++) colmap[x] = (x * sw) / dw;
    for (y = 0; y < dh; y++) rowmap[y] = (y * sh) / dh;
    t0 = now_s();
    for (i = 0; i < frames; i++) {
        for (y = 0; y < dh; y += 32) {
            int r, rows = dh - y < 32 ? dh - y : 32;
            for (r = 0; r < rows; r++) {
                const uint32_t *srow = src + (size_t)rowmap[y + r] * sw;
                uint32_t *brow = band + (size_t)r * dw;
                for (x = 0; x < dw; x++) {
                    uint32_t v = srow[colmap[x]];
                    brow[x] = (v << 24) | ((v & 0xFF00u) << 8) |
                              ((v >> 8) & 0xFF00u) | (v >> 24);
                }
            }
            memcpy(dst + (size_t)y * dw, band,
                   (size_t)rows * dw * sizeof(uint32_t));
        }
        sink += dst[(i * 7919) % (dw * dh)];
    }
    t1 = now_s();
    free(src); free(dst); free(band); free(colmap); free(rowmap);
    (void)sink;
    return (t1 - t0) * 1000.0 / frames;
}

/* Apresentacao v4 em 1080p: upscale 1,5x por padrao 2->3 px. */
static double bench_present_15x(int frames)
{
    const int sw = 1280, sh = 720, dw = 1920, dh = 1080;
    uint32_t *src = (uint32_t *)malloc((size_t)sw * sh * sizeof(uint32_t));
    uint32_t *dst = (uint32_t *)malloc((size_t)dw * dh * sizeof(uint32_t));
    double t0, t1;
    int i, x, y;
    volatile uint32_t sink = 0;
    for (i = 0; i < sw * sh; i++) src[i] = 0xFF000000u | (uint32_t)i;
    t0 = now_s();
    for (i = 0; i < frames; i++) {
        for (y = 0; y < dh; y++) {
            const uint32_t *srow = src + (size_t)((y * 2) / 3) * sw;
            uint32_t *drow = dst + (size_t)y * dw;
            for (x = 0; x < sw; x += 2) {
                uint32_t a = srow[x], b = srow[x + 1];
                int o = (x / 2) * 3;
                a = (a << 24) | ((a & 0xFF00u) << 8) |
                    ((a >> 8) & 0xFF00u) | (a >> 24);
                b = (b << 24) | ((b & 0xFF00u) << 8) |
                    ((b >> 8) & 0xFF00u) | (b >> 24);
                drow[o] = a; drow[o + 1] = a; drow[o + 2] = b;
            }
        }
        sink += dst[(i * 7919) % (dw * dh)];
    }
    t1 = now_s();
    free(src); free(dst);
    (void)sink;
    return (t1 - t0) * 1000.0 / frames;
}

static int bench(Rb4Game *g)
{
    const int frames = 600;
    double t0, t1;
    int i;
    Rb4Input in = zero_input();

    g->state = RB4_STATE_MENU;
    g->menu_sel = 1;
    t0 = now_s();
    for (i = 0; i < frames; i++) rb4_render(g);
    t1 = now_s();
    printf("bench menu:     %.3f ms/frame (%d frames)\n",
           (t1 - t0) * 1000.0 / frames, frames);

    rb4_start_level(g);
    in.axis = 1.0f;
    t0 = now_s();
    for (i = 0; i < frames; i++) {
        /* Varre a camera pela fase inteira para incluir todas as areas. */
        g->px = 200.0f + (float)(i % 300) * 11.0f;
        g->py = 400.0f;
        g->cam_x = g->px - 640.0f;
        if (g->cam_x < 0.0f) g->cam_x = 0.0f;
        if (g->cam_x > g->level.width - 1280.0f)
            g->cam_x = g->level.width - 1280.0f;
        rb4_render(g);
    }
    t1 = now_s();
    printf("bench gameplay: %.3f ms/frame (%d frames, camera varrendo a fase)\n",
           (t1 - t0) * 1000.0 / frames, frames);

    rb4_start_level(g);
    in = zero_input(); in.axis = 1.0f;
    t0 = now_s();
    for (i = 0; i < frames * 10; i++) {
        rb4_step(g, &in, RB4_FIXED_DT);
        if (g->px > 3400.0f) rb4_start_level(g);
    }
    t1 = now_s();
    printf("bench fisica:   %.4f ms/passo (%d passos)\n",
           (t1 - t0) * 1000.0 / (frames * 10), frames * 10);
    printf("bench apresentacao v1 1280x720->1920x1080: %.3f ms/frame\n",
           bench_present(1280, 720, 1920, 1080, frames));
    printf("bench apresentacao v2 640x360->588x441:   %.3f ms/frame\n",
           bench_present(640, 360, 588, 441, frames));
    printf("bench apresentacao v3 2x     960x540->1920x1080: (historico)\n");
    printf("bench apresentacao v4 gather 1280x720->1920x1080: %.3f ms/frame\n",
           bench_present(1280, 720, 1920, 1080, frames));
    printf("bench apresentacao v4 1.5x   1280x720->1920x1080: %.3f ms/frame\n",
           bench_present_15x(frames));
    printf("bench apresentacao v4 1:1    1280x720->1280x720: %.3f ms/frame\n",
           bench_present(1280, 720, 1280, 720, frames));
    printf("(referencia da VM nativa x86_64; nao e o hardware do Xbox 360)\n");
    return 0;
}

int main(int argc, char **argv)
{
    Rb4Game g;
    int rc;
    if (argc < 3) {
        fprintf(stderr,
            "uso: %s provas  <base_dir> <dir_saida>\n"
            "     %s fases   <base_dir> <dir_saida>\n"
            "     %s folha   <base_dir> <dir_saida> [fase_ini fase_fim]\n"
            "     %s seletor <base_dir> <mundo 1-5> <saida.png>\n"
            "     %s camera  <base_dir> <fase> <cam_x> <cam_y> <saida.png>\n"
            "     %s camera  <base_dir> <fase> <cam_x> <cam_y> <dir> <nome.png>\n"
            "     %s cena    <base_dir> <nome> <segundos> <saida.png>\n"
            "     %s pedra3|prancha2 <base_dir> <dir_saida>\n"
            "     %s bench   <base_dir>\n",
            argv[0], argv[0], argv[0], argv[0], argv[0],
            argv[0], argv[0], argv[0], argv[0]);
        return 2;
    }
    if (rb4_init(&g, argv[2]) != 0) {
        fprintf(stderr, "falha ao carregar assets/level de %s\n", argv[2]);
        return 1;
    }
    if (strcmp(argv[1], "provas") == 0) {
        if (argc < 4) { rb4_free(&g); return 2; }
        rc = provas(&g, argv[3]);
    } else if (strcmp(argv[1], "fases") == 0) {
        if (argc < 4) { rb4_free(&g); return 2; }
        rc = provas_fases(&g, argv[3]);
    } else if (strcmp(argv[1], "folha") == 0) {
        int ini = 1, fim = RB4_LEVEL_COUNT;
        if (argc < 4) { rb4_free(&g); return 2; }
        if (argc >= 6) { ini = atoi(argv[4]); fim = atoi(argv[5]); }
        rc = prova_folha(&g, argv[3], ini, fim);
    } else if (strcmp(argv[1], "seletor") == 0) {
        if (argc < 5) { rb4_free(&g); return 2; }
        rc = prova_seletor(&g, atoi(argv[3]), argv[4]);
    } else if (strcmp(argv[1], "cena") == 0) {
        if (argc < 6) { rb4_free(&g); return 2; }
        rc = prova_cena(&g, argv[3], atof(argv[4]), argv[5]);
    } else if (strcmp(argv[1], "camera") == 0) {
        if (argc == 7) {
            rc = prova_camera(&g, atoi(argv[3]), (float)atof(argv[4]),
                              (float)atof(argv[5]), argv[6]);
        } else if (argc >= 8) {
            char path[1024];
            snprintf(path, sizeof(path), "%s/%s", argv[6], argv[7]);
            rc = prova_camera(&g, atoi(argv[3]), (float)atof(argv[4]),
                              (float)atof(argv[5]), path);
        } else { rb4_free(&g); return 2; }
    } else if (strcmp(argv[1], "pedra3") == 0) {
        if (argc < 4) { rb4_free(&g); return 2; }
        rc = prova_pedra_fase3(&g, argv[3]);
    } else if (strcmp(argv[1], "prancha2") == 0) {
        if (argc < 4) { rb4_free(&g); return 2; }
        rc = prova_prancha_fase2(&g, argv[3]);
    } else if (strcmp(argv[1], "bench") == 0) {
        rc = bench(&g);
    } else {
        rc = 2;
    }
    rb4_free(&g);
    return rc;
}
