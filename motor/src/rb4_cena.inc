/* rb4_cena.inc - cenas (intro/derrota de chefe) em quadros JPEG.
 * Arquivos: <base>/redball4/cenas/<nome>.mjpeg (JPEGs concatenados,
 * 12 fps) decodificados com stb_image (dominio publico).
 * Pulavel com A/B/Start.
 * v74 (cenas travando no console): streaming de verdade -- o arquivo
 * NAO fica inteiro na memoria (boss3 = 9,3 MiB); na abertura so o
 * indice de offsets e montado lendo em blocos, cada quadro e lido
 * para um buffer reutilizavel e decodificado sem malloc por quadro,
 * e a ampliacao 854x480 -> 1280x720 usa mapas de coluna/linha
 * pre-calculados (antes: 921 mil divisoes por quadro + varredura de
 * marcadores desde o inicio a cada quadro + malloc/free por quadro).
 * Quadro repetido nao e redesenhado. Tudo liberado ao sair. */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
/* v71-leve: habilita o inflate zlib do stb_image (dominio publico,
 * ja vendorado para as cenas JPEG) para descomprimir os .argb da
 * variante leve; sem isto STBI_ONLY_JPEG desliga o zlib. */
#define STBI_SUPPORT_ZLIB
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
/* v191: arena retida p/ o stb durante o decode da cena (antes
 * ~8 malloc/free de ~1,86 MB por quadro). Ativa so dentro do
 * stbi_load da cena; fora dela (zlib da variante leve) volta
 * ao malloc/free/realloc normais. */
static unsigned char *cena_arena = NULL;
static size_t cena_arena_cap = 0, cena_arena_pos = 0;
static int cena_arena_ativa = 0;
static void *cena_stbi_malloc(size_t sz)
{
    size_t alinhado = (sz + 15u) & ~(size_t)15u;
    void *p;
    if (!cena_arena_ativa) return malloc(sz);
    if (!cena_arena) {
        cena_arena_cap = 2621440u; /* 2,5 MB retidos */
        cena_arena = (unsigned char *)malloc(cena_arena_cap);
        if (!cena_arena) { cena_arena_cap = 0; return malloc(sz); }
    }
    if (cena_arena_pos + alinhado > cena_arena_cap)
        return malloc(sz); /* estouro: heap normal */
    p = cena_arena + cena_arena_pos;
    cena_arena_pos += alinhado;
    return p;
}
static void cena_stbi_free(void *p)
{
    if (p && cena_arena && (unsigned char *)p >= cena_arena &&
        (unsigned char *)p < cena_arena + cena_arena_cap)
        return; /* arena: reset por decode */
    free(p);
}
static void *cena_stbi_realloc_sized(void *p, size_t oldsz,
                                     size_t newsz)
{
    void *np;
    if (!cena_arena_ativa) return realloc(p, newsz);
    np = cena_stbi_malloc(newsz);
    if (np && p) memcpy(np, p, oldsz < newsz ? oldsz : newsz);
    cena_stbi_free(p);
    return np;
}
#define STBI_MALLOC(sz) cena_stbi_malloc(sz)
#define STBI_FREE(p) cena_stbi_free(p)
#define STBI_REALLOC_SIZED(p, oldsz, newsz) \
    cena_stbi_realloc_sized(p, oldsz, newsz)
#include "stb_image.h"

static const char *const cena_nomes[8] = {
    "intro1", "boss1", "boss2", "boss3",
    "intro4", "boss4", "intro5", "boss5"
};
/* cena por fase: intro ao entrar, boss ao vencer o chefe */
static int cena_intro_da_fase(int level)
{
    if (level == 1) return 0;
    if (level == 46) return 4;
    if (level == 61) return 6;
    return -1;
}
static int cena_boss_da_fase(int level)
{
    if (level == 15) return 1;
    if (level == 30) return 2;
    if (level == 45) return 3;
    if (level == 60) return 5;
    if (level == 75) return 7;
    return -1;
}

static Rb4File *cena_file = NULL; /* v247: fatia do dados-cenas.pak */
static long *cena_offsets = NULL;   /* inicio de cada JPEG */
static long *cena_sizes = NULL;
static int cena_idx_cap = 0;        /* v155: buffers retidos */
static int cena_frames = 0;
static int cena_frame_atual = -1;
static int cena_renderizado = -1;
static unsigned char *cena_jpeg = NULL;
static long cena_jpeg_cap = 0;
static long cena_file_pos = -1;          /* v77: posicao sequencial */
static uint32_t *cena_px = NULL;
static int cena_w = 0, cena_h = 0, cena_px_cap = 0;
/* v191: proximo quadro pre-decodificado nos periodos de
 * repeticao (antes decode+conversao+upscale+present caiam
 * todos no mesmo periodo de vsync do quadro novo). */
static uint32_t *cena_px_next = NULL;
static int cena_px_next_cap = 0;
static int cena_frame_next = -1;  /* quadro em cena_px_next */
static int cena_next_falhou = -1; /* pre-decode falhou neste */
static int cena_direct = 0;       /* plataforma apresenta direto */
static int cena_erro = 0; /* v137: terminou por erro de leitura */
/* v169 (cenas travando): decode preguiçoso -- cena_step so
 * avanca o relogio e marca o quadro pendente; quem decodifica
 * e cena_resolver_pendente no FIM do rb4_update (quadro final
 * do update) ou no cena_render. Antes cada passo fixo
 * decodificava: abaixo de 12 fps de render, quadros nunca
 * exibidos eram decodificados (a 10 fps, 43 de 256 na
 * intro1; a 4 fps, 171), amplificando o engasgo. Teto de 1
 * decode com sucesso por quadro de video. */
static int cena_pendente = -1; /* quadro aguardando decode */
static long cena_decodes = 0;  /* contador p/ teste/log */
#include "rb4_cena_idx.inc"
static int cena_colmap[RB4_FB_W];
static int cena_rowmap[RB4_FB_H];

static void cena_fechar(void)
{
    if (cena_file) { rb4_fclose(cena_file); cena_file = NULL; }
    /* v155: buffers da cena retidos e reutilizados (grow-only),
     * sem free em massa ao sair da intro, bem antes da
     * transicao de fase onde o console trava. */
    cena_file_pos = -1;
    cena_frames = 0;
    cena_frame_atual = -1;
    cena_renderizado = -1;
    cena_pendente = -1;
    cena_frame_next = -1;
    cena_next_falhou = -1;
    cena_w = cena_h = 0;
}

static int cena_abrir(Rb4Game *g, int id)
{
    char path[1024];
    /* v76: buffer estatico pequeno (era 64 KB na stack, somado ao
     * decode JPEG logo depois no mesmo caminho de chamada). */
    static unsigned char buf[65536];
    long pos = 0, frame_start = -1;
    int prev = -1, cap = cena_idx_cap;
    size_t got;
    progress(g, "cena-abrindo", id, 8);
    cena_fechar();
    snprintf(path, sizeof(path), "%s/redball4/cenas/%s.mjpeg",
             g->base_dir, cena_nomes[id]);
    cena_file = rb4_fopen(path);
    if (!cena_file) return -1;
    /* v77: buffer de leitura grande (o BUFSIZ do newlib e 1 KB;
     * sem isto a varredura do indice e cada quadro pagavam seek+
     * leituras minusculas no pendrive). */
    /* v191: read-ahead de 1 MB retido (era 256 KB, refill a
     * cada ~9 quadros no meio da cena). */
    /* v247: read-ahead de 128 KB mora na camada de pacotes. */
    cena_file_pos = 0;
    cena_erro = 0;
    /* v137: indice embutido -- sem varrer ate 9,7 MB do pendrive
     * antes do primeiro quadro (hitch + underrun de audio).
     * So vale se o tamanho total bater; senao varredura abaixo. */
    if (rb4_fsize(cena_file) == cena_idx_bytes[id]) {
        int fi; long off = 0;
        cena_frames = cena_idx_frames[id];
        if (cena_frames > cena_idx_cap) {
            long *no = (long *)realloc(cena_offsets,
                (size_t)cena_frames * sizeof(long));
            long *ns = (long *)realloc(cena_sizes,
                (size_t)cena_frames * sizeof(long));
            if (!no || !ns) {
                if (no) cena_offsets = no;
                if (ns) cena_sizes = ns;
                cena_fechar();
                return -1;
            }
            cena_offsets = no;
            cena_sizes = ns;
            cena_idx_cap = cena_frames;
        }
        for (fi = 0; fi < cena_frames; fi++) {
            cena_offsets[fi] = off;
            cena_sizes[fi] = cena_idx[id][fi];
            off += cena_sizes[fi];
        }
        cena_frame_atual = -1;
        cena_renderizado = -1;
        progress(g, "cena-pronta", cena_frames, cena_frames);
        return 0;
    }
    if (rb4_fseek(cena_file, 0, SEEK_SET) != 0) { cena_fechar(); return -1; }
    cena_file_pos = 0;
    /* Indice em uma passada por blocos: FFD8 abre, FFD9 fecha
     * (dentro do JPEG, FF e escapado como FF00). */
    while ((got = rb4_fread(buf, 1, sizeof(buf), cena_file)) > 0) {
        size_t i;
        for (i = 0; i < got; i++, pos++) {
            int b = buf[i];
            if (prev == 0xFF && b == 0xD8 && frame_start < 0)
                frame_start = pos - 1;
            else if (prev == 0xFF && b == 0xD9 && frame_start >= 0) {
                if (cena_frames == cap) {
                    long *no, *ns;
                    cap = cap ? cap * 2 : 128;
                    no = (long *)realloc(cena_offsets,
                                         (size_t)cap * sizeof(long));
                    ns = (long *)realloc(cena_sizes,
                                         (size_t)cap * sizeof(long));
                    if (!no || !ns) {
                        /* v134/v155: buffers retidos; so
                         * atualiza o que realocou. */
                        if (no) cena_offsets = no;
                        if (ns) cena_sizes = ns;
                        cena_fechar();
                        return -1;
                    }
                    cena_offsets = no; cena_sizes = ns;
                    cena_idx_cap = cap;
                }
                cena_offsets[cena_frames] = frame_start;
                cena_sizes[cena_frames] = pos + 1 - frame_start;
                cena_frames++;
                frame_start = -1;
            }
            prev = b;
        }
    }
    if (cena_frames == 0) { cena_fechar(); return -1; }
    /* v169: copia parcial (truncada) toca o que tem, mas NAO
     * marca a intro como vista -- antes 3 quadros truncados
     * gravavam scenes_seen e a intro nunca mais aparecia
     * inteira. Byte extra no fim (quadros completos) segue
     * marcando, como antes. */
    if (cena_frames != cena_idx_frames[id] ||
        pos < cena_idx_bytes[id])
        cena_erro = 1;
    cena_file_pos = pos; /* EOF apos a varredura */
    cena_frame_atual = -1;
    cena_renderizado = -1;
    progress(g, "cena-pronta", cena_frames, cena_frames);
    return 0;
}

/* Decodifica o quadro n para *px_out (grow-only).
 * Retorna 0 ok, 1 fim/erro. */
static int cena_decodificar(int n, uint32_t **px_out, int *cap_out,
                            int *w_out, int *h_out)
{
    int w, h, comp, i;
    unsigned char *rgb;
    if (!cena_file || n < 0 || n >= cena_frames) return 1;
    if (cena_sizes[n] > cena_jpeg_cap) {
        unsigned char *nb = (unsigned char *)realloc(
            cena_jpeg, (size_t)cena_sizes[n]);
        if (!nb) return 1;
        cena_jpeg = nb;
        cena_jpeg_cap = cena_sizes[n];
    }
    /* v77: quadros sao sequenciais; seek so quando fora de ordem
     * (seek mata o read-ahead do stdio). */
    if (cena_file_pos != cena_offsets[n] &&
        rb4_fseek(cena_file, cena_offsets[n], SEEK_SET) != 0) {
        cena_file_pos = -1;
        return 1;
    }
    if (rb4_fread(cena_jpeg, 1, (size_t)cena_sizes[n], cena_file) !=
            (size_t)cena_sizes[n]) {
        cena_file_pos = -1;
        return 1;
    }
    cena_file_pos = cena_offsets[n] + cena_sizes[n];
    cena_arena_pos = 0;
    cena_arena_ativa = 1;
    rgb = stbi_load_from_memory(cena_jpeg, (int)cena_sizes[n],
                                &w, &h, &comp, 3);
    cena_arena_ativa = 0;
    if (!rgb) return 1;
    /* v76: dimensoes fora do esperado = quadro invalido, nao
     * alocacao gigante nem escrita fora do mapa de linhas. */
    if (w <= 0 || h <= 0 || w > 2048 || h > 2048) {
        stbi_image_free(rgb);
        return 1;
    }
    if (w * h > *cap_out) {
        uint32_t *np = (uint32_t *)realloc(
            *px_out, (size_t)w * h * sizeof(uint32_t));
        if (!np) { stbi_image_free(rgb); return 1; }
        *px_out = np;
        *cap_out = w * h;
    }
    for (i = 0; i < w * h; i++)
        (*px_out)[i] = 0xFF000000u | ((uint32_t)rgb[i * 3] << 16) |
                     ((uint32_t)rgb[i * 3 + 1] << 8) | rgb[i * 3 + 2];
    stbi_image_free(rgb);
    *w_out = w; *h_out = h;
    return 0;
}

static void cena_definir_dims(int w, int h)
{
    if (w != cena_w || h != cena_h) {
        int x, y;
        cena_w = w; cena_h = h;
        for (x = 0; x < RB4_FB_W; x++)
            cena_colmap[x] = x * w / RB4_FB_W;
        for (y = 0; y < RB4_FB_H; y++)
            cena_rowmap[y] = y * h / RB4_FB_H;
    }
}

/* Decodifica o quadro n como atual. Retorna 0 ok, 1 fim/erro. */
static int cena_quadro(int n)
{
    int w, h;
    if (n == cena_frame_atual && cena_px) return 0;
    if (cena_decodificar(n, &cena_px, &cena_px_cap, &w, &h) != 0)
        return 1;
    cena_definir_dims(w, h);
    cena_frame_atual = n;
    cena_frame_next = -1;
    cena_next_falhou = -1;
    return 0;
}

/* v191: pre-decodifica o proximo quadro (periodo de repeticao,
 * present repetido pulado pela plataforma). Falha nao encerra:
 * o caminho normal tenta de novo quando o quadro vencer. */
static void cena_predecodificar(void)
{
    int n = cena_frame_atual + 1, w, h;
    if (!cena_file || n < 0 || n >= cena_frames) return;
    if (cena_frame_next == n || cena_next_falhou == n) return;
    if (cena_decodificar(n, &cena_px_next, &cena_px_next_cap,
                         &w, &h) != 0 ||
        (cena_w && (w != cena_w || h != cena_h))) {
        cena_next_falhou = n;
        cena_frame_next = -1;
        return;
    }
    cena_frame_next = n;
    cena_decodes++;
}

static void cena_iniciar(Rb4Game *g, int id, int next_level, int ret)
{
    if (cena_abrir(g, id) != 0) {
        /* sem arquivo de cena: segue o fluxo normal */
        if (ret == 1) finish_level(g);
        else if (ret == 2) g->state = RB4_STATE_FIM;
        /* v187: intro (mesmo sem arquivo) entra sem LEVEL. */
        else if (next_level > 0) { g->current_level = next_level; start_level_apos_cena(g); }
        else g->state = RB4_STATE_SELETOR;
        return;
    }
    g->scene_id = id;
    g->scene_t = 0.0f;
    g->scene_next_level = next_level;
    g->scene_return = ret;
    g->state = RB4_STATE_CENA;
    cena_quadro(0); /* primeiro quadro ja decodificado */
}

static void cena_terminar(Rb4Game *g)
{
    int ret = g->scene_return;
    int next = g->scene_next_level;
    progress(g, "cena-fim", g->scene_id, 8);
    cena_fechar();
    /* v103: intro vista so ao terminar/pular.
     * v112: testes nao marca no save da normal. */
#if !RB4_TESTE_TUDO_LIBERADO
    if (ret == 0 && !cena_erro && g->scene_id >= 0 &&
        !(g->scenes_seen & (1 << g->scene_id))) {
        g->scenes_seen |= (1 << g->scene_id);
        g->save_dirty = 1;
    }
#endif
    g->scene_id = -1;
    if (ret == 1) finish_level(g);
    else if (ret == 2) g->state = RB4_STATE_FIM;
    else if (next > 0) {
        g->current_level = next;
        /* v169: a fase da intro ja foi carregada ANTES da cena
         * (seletor/fim de fase); recarregar era IO+parse+caches
         * em dobro bem na transicao cena->fase, e se a 2a carga
         * falhasse o jogador caia no seletor com a fase ja
         * residente. Mesmo padrao de start_level_ex. */
        /* v187: sem som de passar de fase apos a intro. */
        if (g->loaded_level == next) start_level_apos_cena(g);
        else if (rb4_load_level(g, next) == 0) start_level_apos_cena(g);
        else { /* v108: mesmo caminho da carga que falhou */
            selector_sync_to_level(g, next);
            g->selector_notice = 2;
            g->selector_notice_t = 2.0f;
            g->state = RB4_STATE_SELETOR;
        }
    } else g->state = RB4_STATE_SELETOR;
}

static void cena_step(Rb4Game *g, const Rb4Input *in, float dt)
{
    /* Pulo primeiro: responde no mesmo quadro, sem decodificar. */
    if (in->confirm_pressed || in->back_pressed || in->pause_pressed) {
        cena_terminar(g);
        return;
    }
    /* v169: so o relogio anda aqui; o decode do quadro final
     * do update fica para cena_resolver_pendente. Duracao e
     * conteudo da cena intocados (alvo = scene_t*12). */
    g->scene_t += dt;
    cena_pendente = (int)(g->scene_t * 12.0f);
}

/* v169: resolve o quadro pendente: no maximo 1 decode com
 * sucesso por chamada (quadro de video), nunca quadros
 * intermediarios que ninguem veria. Chamado no fim de
 * rb4_update e no cena_render (quem usa rb4_step direto). */
static void cena_resolver_pendente(Rb4Game *g)
{
    int alvo, tent;
    if (g->state != RB4_STATE_CENA || cena_pendente < 0) return;
    alvo = cena_pendente;
    cena_pendente = -1;
    if (alvo >= cena_frames) { cena_terminar(g); return; }
    if (alvo == cena_frame_atual) {
        /* v191: periodo de repeticao -- pre-decodifica o
         * proximo aqui, nao no periodo do quadro novo. */
        cena_predecodificar();
        return;
    }
    if (alvo == cena_frame_next && cena_px_next) {
        /* v191: troca de ponteiros, zero decode neste periodo */
        uint32_t *tmp = cena_px;
        int tmp_cap = cena_px_cap;
        cena_px = cena_px_next;
        cena_px_cap = cena_px_next_cap;
        cena_px_next = tmp;
        cena_px_next_cap = tmp_cap;
        cena_frame_atual = alvo;
        cena_frame_next = -1;
        cena_next_falhou = -1;
        return;
    }
    /* v137: quadro ruim (copia parcial) pula p/ o proximo;
     * so encerra apos 3 falhas seguidas, sem marcar intro.
     * Tentativas falhas nao sao decode de quadro exibido. */
    for (tent = 0; tent < 3 && alvo + tent < cena_frames; tent++)
        if (cena_quadro(alvo + tent) == 0) {
            cena_decodes++;
            if (tent) g->scene_t = (alvo + tent) / 12.0f;
            return;
        }
    cena_erro = 1;
    cena_terminar(g);
}

long rb4_scene_decodes(void) { return cena_decodes; }

void rb4_scene_set_direct_present(int on) { cena_direct = on != 0; }
int rb4_scene_frame(void) { return cena_frame_atual; }
const uint32_t *rb4_scene_pixels(int *w, int *h)
{
    if (!cena_px || cena_frame_atual < 0) return NULL;
    if (w) *w = cena_w;
    if (h) *h = cena_h;
    return cena_px;
}

static void cena_render(Rb4Game *g)
{
    int x, y;
    cena_resolver_pendente(g); /* v169: quadro final, 1 decode */
    if (g->state != RB4_STATE_CENA) return; /* terminou aqui */
    if (!cena_px) {
        memset(g->fb, 0, (size_t)RB4_FB_W * RB4_FB_H * sizeof(uint32_t));
        return;
    }
    /* v191: plataforma apresenta 854x480 direto na janela;
     * sem ampliar p/ o fb (nearest duplo) neste caminho. */
    if (cena_direct) { cena_renderizado = cena_frame_atual; return; }
    if (cena_renderizado == cena_frame_atual) return;
    for (y = 0; y < RB4_FB_H; y++) {
        uint32_t *row = g->fb + y * RB4_FB_W;
        const uint32_t *srow = cena_px + cena_rowmap[y] * cena_w;
        for (x = 0; x < RB4_FB_W; x++)
            row[x] = srow[cena_colmap[x]];
    }
    cena_renderizado = cena_frame_atual;
}
