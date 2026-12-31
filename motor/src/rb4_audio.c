/*
 * rb4_audio.c - Mixer de audio portatil (C99).  Ver rb4_audio.h.
 *
 * Custo por quadro (256 amostras a 48 kHz): musica mono interpolada +
 * ate 8 vozes estereo, tudo float simples e sem alocacao.  A saida
 * passa por soft clip acima de 0,8 (assintota em 1,0): picos somados
 * de musica+efeitos comprimem suave em vez de clipar duro.
 */
#include "rb4_audio.h"
#include "rb4.h" /* v247: rb4_fopen (pacotes) */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Rampas de ganho por amostra (escala cheia): musica ~20 ms,
 * efeitos ~5 ms.  Evitam clique ao ligar/desligar. */
#define RB4_AUDIO_MUSICA_RAMP (1.0f / 960.0f)
#define RB4_AUDIO_SOM_RAMP    (1.0f / 240.0f)
#define RB4_AUDIO_INV_32768   (1.0f / 32768.0f)

/* v74: efeitos originais do Lucas (Sounds.zip), mono 24 kHz
 * s16be, upsample x2 na mixagem (1/4 da memoria do estereo 48k).
 * Musicas ja eram os .ogg originais dele convertidos (conferido
 * byte a byte: menu/game1-5/boss/boss3), em streaming 512 KB. */
static const char *const rb4_audio_sfx_files[RB4_AUDIO_SFX_COUNT] = {
    "pulo.pcm", "estrela.pcm", "queda.pcm", "vitoria.pcm", "dano.pcm",
    "pisada.pcm", "mola.pcm", "checkpoint.pcm", "coracao.pcm",
    "botao.pcm", "chefe.pcm", "pulo2.pcm", "pulo3.pcm", "chave.pcm",
    "porta.pcm", "explosao.pcm", "agua.pcm", "afogar.pcm",
    "laser.pcm", "tiro.pcm", "raio.pcm", "chefe-cansado.pcm",
    "clique.pcm", "pausa.pcm", "gravidade.pcm", "velocidade.pcm",
    "anjo.pcm", "nivel.pcm", "chefe-pulo.pcm", "capacete.pcm",
    "ninja.pcm", "porta-fim.pcm",
    "inimigo-morte.pcm", "ninja-soco.pcm", "medalha.pcm",
    "escada.pcm", "teleporte.pcm", "prensa.pcm", "corrente.pcm",
    "laser-liga.pcm", "laser-desliga.pcm", "porta-desliza.pcm",
    "reset.pcm", "caixa-queda.pcm", "chefe-grrr.pcm",
    "chefe5-crash.pcm", "boom-bravo.pcm",
    "despausa.pcm", "tiro2.pcm", "tiro3.pcm", "explosao2.pcm", /* v99 */
    "triangulo.pcm", /* v101 */
    "boom-apito.pcm", /* v217 flashlight_blink original */
    "minotauro-viu.pcm", /* v217 box_seeyou original */
    "triste.pcm", /* v226 need_reset do Lucas */
    "chefe-pulo-boom.pcm" /* v229 boss_jump_boom original */
};

static int rb4_audio_host_little_endian(void)
{
    const uint32_t v = 1;
    return *(const unsigned char *)&v == 1;
}

/* Le um .pcm s16be inteiro.  Retorna buffer (malloc) ou NULL;
 * *frames_out recebe o nº de frames (canais intercalados). */
static int16_t *rb4_audio_load_pcm(const char *path, int channels,
                                   uint32_t *frames_out)
{
    Rb4File *f;
    long size;
    int16_t *buf;
    size_t count, i;

    *frames_out = 0;
    f = rb4_fopen(path); /* v247: pacote ou solto */
    if (!f)
        return NULL;
    if ((size = rb4_fsize(f)) <= 0) {
        rb4_fclose(f);
        return NULL;
    }
    /* descarta frame parcial no fim, se houver */
    size -= size % (2 * channels);
    if (size <= 0) {
        rb4_fclose(f);
        return NULL;
    }
    buf = (int16_t *)malloc((size_t)size);
    if (!buf) {
        rb4_fclose(f);
        return NULL;
    }
    if (rb4_fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        rb4_fclose(f);
        return NULL;
    }
    rb4_fclose(f);

    count = (size_t)size / 2;
    if (rb4_audio_host_little_endian()) {
        /* arquivo e big-endian; no PPC (BE) este laco nao existe */
        for (i = 0; i < count; i++) {
            uint16_t v = (uint16_t)buf[i];
            buf[i] = (int16_t)((v >> 8) | (v << 8));
        }
    }
    *frames_out = (uint32_t)(count / (size_t)channels);
    return buf;
}

#define RB4_AUDIO_MUSICA_BUF_FRAMES (256 * 1024) /* 512 KB */
/* v77: refill em pedacos (antes 512 KB de uma vez dentro do
 * audio_fill: pico de ~120 ms a cada ~11 s no pendrive).
 * v128: 64k frames = 128 KB, igual ao buffer stdio: a leitura
 * real do pendrive continua 128 KB a cada ~2,7 s (mesmo pico
 * de antes, agregado), mas com 4x menos refills/fread no meio
 * do frame de gameplay. Buffer de 512 KB comporta. */
/* v247 desempenho: refill de 16k frames (32 KB) em vez de
 * 64k (128 KB): a leitura do pendrive no meio do quadro
 * fica ~4x menor (hitch menor, mais frequente); o buffer
 * do pacote de audio acompanha (32 KB, rb4_pack.inc). */
#define RB4_AUDIO_MUSICA_CHUNK_FRAMES (16 * 1024)

/* v247: o buffer de leitura de 128 KB mora na camada de
 * pacotes (rb4_pack.inc); streaming le a fatia do
 * dados-audio.pak com o mesmo padrao sequencial. */
static void rb4_audio_musica_setbuf(Rb4Audio *a, Rb4File *f)
{
    (void)a; (void)f;
}

static size_t rb4_audio_musica_read(Rb4Audio *a, int16_t *dst,
                                    uint32_t start, size_t want)
{
    Rb4File *f = (Rb4File *)a->musica_file;
    size_t got = 0;
    if (!f || !dst || a->musica_frames == 0)
        return 0;
    if (start >= a->musica_frames)
        start = 0;
    if (want > (size_t)(a->musica_frames - start))
        want = (size_t)(a->musica_frames - start);
    if (a->musica_file_pos != start &&
        rb4_fseek(f, (long)start * 2L, SEEK_SET) != 0) {
        a->musica_file_pos = 0xFFFFFFFFu;
        a->musica_erro = 1;
        return 0;
    }
    while (got < want) {
        size_t n = rb4_fread(dst + got, 2, want - got, f);
        if (n == 0)
            break;
        got += n;
    }
    if (rb4_audio_host_little_endian()) {
        size_t i;
        for (i = 0; i < got; i++) {
            uint16_t v = (uint16_t)dst[i];
            dst[i] = (int16_t)((v >> 8) | (v << 8));
        }
    }
    a->musica_file_pos = start + (uint32_t)got;
    return got;
}

static void rb4_audio_musica_refill(Rb4Audio *a, uint32_t start)
{
    Rb4File *f = (Rb4File *)a->musica_file;
    size_t want, got = 0;
    if (!f || !a->musica || a->musica_frames == 0)
        return;
    if (start >= a->musica_frames)
        start = 0;
    /* v191: trilha de cena vem inteira no buffer (chunk =
     * faixa toda, pre-carregada na abertura); musica normal
     * mantem o chunk de 64k. */
    want = a->musica_chunk_frames ? a->musica_chunk_frames
                                  : RB4_AUDIO_MUSICA_CHUNK_FRAMES;
    if (a->musica_cap_frames && want > a->musica_cap_frames)
        want = a->musica_cap_frames;
    if (want > (size_t)(a->musica_frames - start))
        want = (size_t)(a->musica_frames - start);
    /* v103: leitura sequencial sem fseek (nao descarta o
     * buffer stdio de 128KB a cada 0,68s no frame). */
    if (a->musica_file_pos != start &&
        rb4_fseek(f, (long)start * 2L, SEEK_SET) != 0) {
        a->musica_buf_frames = 0;
        a->musica_file_pos = 0xFFFFFFFFu;
        a->musica_erro = 1; /* v118: sem retry por amostra */
        return;
    }
    while (got < want) {
        size_t n = rb4_fread(a->musica + got, 2, want - got, f);
        if (n == 0)
            break;
        got += n;
    }
    if (rb4_audio_host_little_endian()) {
        size_t i;
        for (i = 0; i < got; i++) {
            uint16_t v = (uint16_t)a->musica[i];
            a->musica[i] = (int16_t)((v >> 8) | (v << 8));
        }
    }
    a->musica_file_pos = start + (uint32_t)got;
    a->musica_buf_start = start;
    a->musica_buf_frames = (uint32_t)got;
    if (got == 0) a->musica_erro = 1; /* v118 */
}

/* Amostra da musica na posicao pos (com refill se saiu do buffer).
 * Retorna 0 se o streaming falhou: silencio, nunca crash. */
static int16_t rb4_audio_musica_sample(Rb4Audio *a, uint32_t pos)
{
    if (pos >= a->musica_frames)
        pos = 0;
    /* v249: chunk ja lido no tempo ocioso: troca de ponteiro,
     * sem fread do pendrive no meio do quadro. */
    if ((pos < a->musica_buf_start ||
         pos >= a->musica_buf_start + a->musica_buf_frames) &&
        a->musica_next_frames > 0 &&
        pos >= a->musica_next_start &&
        pos < a->musica_next_start + a->musica_next_frames) {
        int16_t *tmp = a->musica;
        a->musica = a->musica_next;
        a->musica_next = tmp;
        a->musica_buf_start = a->musica_next_start;
        a->musica_buf_frames = a->musica_next_frames;
        a->musica_next_frames = 0;
    }
    if (!a->musica_erro && /* v118: falha nao vira IO/amostra */
        (pos < a->musica_buf_start ||
         pos >= a->musica_buf_start + a->musica_buf_frames)) {
        a->musica_next_frames = 0; /* salto: prefetch nao vale */
        rb4_audio_musica_refill(a, pos);
    }
    if (pos < a->musica_buf_start ||
        pos >= a->musica_buf_start + a->musica_buf_frames)
        return 0;
    return a->musica[pos - a->musica_buf_start];
}

/* v249 desempenho (Lucas: ainda travando): o refill de
 * 32 KB do pendrive caia no meio do quadro a cada ~0,68 s.
 * Agora o proximo chunk e lido no tempo ocioso do pacer
 * (rb4_audio_prefetch) para um buffer reserva; na virada do
 * chunk a amostra so troca os ponteiros. Mesmas amostras,
 * mesma ordem: audio identico. */
void rb4_audio_prefetch(Rb4Audio *a)
{
    uint32_t next_start, pos;
    size_t got;
    if (!a || !a->musica_file || a->musica_erro ||
        a->musica_refill_pausado || a->musica_chunk_frames ||
        a->musica_frames == 0 || a->musica_buf_frames == 0)
        return; /* cena ja vem inteira; sem IO na carga */
    pos = a->musica_pos;
    if (pos < a->musica_buf_start ||
        pos >= a->musica_buf_start + a->musica_buf_frames)
        return;
    if (a->musica_buf_start + a->musica_buf_frames - pos >
        RB4_AUDIO_MUSICA_CHUNK_FRAMES / 2)
        return; /* ainda falta metade do chunk: cedo demais */
    next_start = a->musica_buf_start + a->musica_buf_frames;
    if (next_start >= a->musica_frames)
        next_start = 0;
    if (a->musica_next_frames > 0 &&
        a->musica_next_start == next_start)
        return; /* ja lido */
    if (!a->musica_next) {
        a->musica_next = (int16_t *)malloc(
            RB4_AUDIO_MUSICA_CHUNK_FRAMES * sizeof(int16_t));
        if (!a->musica_next)
            return; /* sem reserva: refill antigo continua */
    }
    got = rb4_audio_musica_read(a, a->musica_next, next_start,
                                RB4_AUDIO_MUSICA_CHUNK_FRAMES);
    a->musica_next_start = next_start;
    a->musica_next_frames = (uint32_t)got;
}

int rb4_audio_init_dir(Rb4Audio *a, const char *audio_dir)
{
    char path[512];
    int loaded = 0;
    int i;

    if (!a || !audio_dir)
        return -1;
    memset(a, 0, sizeof(*a));
    snprintf(a->audio_dir, sizeof(a->audio_dir), "%s", audio_dir);
    a->musica_mundo = -1; /* v118: 1a troca carrega o menu */
    a->musica_ligada = 1;
    a->som_ligado = 1;
    a->musica_vol = 0.70f;
    a->som_vol = 0.95f;
    /* ganhos comecam em 0: primeiro render faz fade-in */

    /* v118: sem musica.pcm no pacote; buffer/faixa na
     * primeira troca (menu) via set_musica_mundo. */
    for (i = 0; i < RB4_AUDIO_SFX_COUNT; i++) {
        snprintf(path, sizeof(path), "%s/%s", audio_dir,
                 rb4_audio_sfx_files[i]);
        a->sfx[i] = rb4_audio_load_pcm(path, 1, &a->sfx_frames[i]);
        if (a->sfx[i]) {
            /* v76: i+1 chega a 32 (32 efeitos); 1u<<32 e UB. */
            if (i + 1 < 32)
                a->loaded_mask |= 1u << (i + 1);
            loaded++;
        }
    }
    /* v75: loop da serra (nao conta na mascara de eventos). */
    snprintf(path, sizeof(path), "%s/serra.pcm", audio_dir);
    a->serra = rb4_audio_load_pcm(path, 1, &a->serra_frames);
    if (a->serra) loaded++;
    /* v133: loop da esteira (conveer.ogg original). */
    snprintf(path, sizeof(path), "%s/esteira.pcm", audio_dir);
    a->esteira = rb4_audio_load_pcm(path, 1, &a->esteira_frames);
    if (a->esteira) loaded++;
    /* v118: primeira faixa = menu (sem musica.pcm). */
    rb4_audio_set_musica_mundo(a, 0);
    if (a->musica_frames > 0) loaded++;
    return loaded;
}

int rb4_audio_init(Rb4Audio *a, const char *base_dir)
{
    char dir[512];

    if (!a || !base_dir)
        return -1;
    snprintf(dir, sizeof(dir), "%s/redball4/audio", base_dir);
    return rb4_audio_init_dir(a, dir);
}

void rb4_audio_free(Rb4Audio *a)
{
    int i;

    if (!a)
        return;
    if (a->musica_file) {
        rb4_fclose((Rb4File *)a->musica_file);
        a->musica_file = NULL;
    }
    free(a->musica_iobuf);
    a->musica_iobuf = NULL;
    free(a->musica);
    a->musica = NULL;
    free(a->musica_next);
    a->musica_next = NULL;
    a->musica_next_frames = 0;
    a->musica_frames = 0;
    a->musica_buf_start = 0; a->musica_file_pos = 0xFFFFFFFFu;
    a->musica_buf_frames = 0;
    for (i = 0; i < RB4_AUDIO_SFX_COUNT; i++) {
        free(a->sfx[i]);
        a->sfx[i] = NULL;
        a->sfx_frames[i] = 0;
    }
    free(a->serra);
    a->serra = NULL;
    a->serra_frames = 0;
    free(a->esteira);
    a->esteira = NULL;
    a->esteira_frames = 0;
    a->loaded_mask = 0;
}

void rb4_audio_set_musica(Rb4Audio *a, int ligada)
{
    if (a)
        a->musica_ligada = ligada != 0;
}

void rb4_audio_set_som(Rb4Audio *a, int ligado)
{
    if (a)
        a->som_ligado = ligado != 0;
}

static float rb4_audio_clamp01(float v)
{
    if (v < 0.0f)
        return 0.0f;
    if (v > 1.0f)
        return 1.0f;
    return v;
}

void rb4_audio_set_volumes(Rb4Audio *a, float musica_vol, float som_vol)
{
    if (!a)
        return;
    a->musica_vol = rb4_audio_clamp01(musica_vol);
    a->som_vol = rb4_audio_clamp01(som_vol);
}

void rb4_audio_set_serra(Rb4Audio *a, float nivel)
{
    if (!a) return;
    a->serra_level = rb4_audio_clamp01(nivel);
}

void rb4_audio_set_esteira(Rb4Audio *a, float nivel)
{
    if (!a) return;
    a->esteira_level = rb4_audio_clamp01(nivel);
}

void rb4_audio_play(Rb4Audio *a, int sfx)
{
    Rb4AudioVoice *voice = NULL;
    int i;

    if (!a || !a->som_ligado)
        return;
    if (sfx < 0 || sfx >= RB4_AUDIO_SFX_COUNT || !a->sfx[sfx])
        return;
    /* v103: no maximo 3 vozes de tiro (73/74 saturavam o
     * mixer e roubavam dano/chave/porta). */
    if (sfx == RB4_AUDIO_TIRO || sfx == RB4_AUDIO_TIRO2 ||
        sfx == RB4_AUDIO_TIRO3) {
        int tiros = 0;
        for (i = 0; i < RB4_AUDIO_MAX_VOICES; i++)
            if (a->voices[i].active &&
                (a->voices[i].sfx == RB4_AUDIO_TIRO ||
                 a->voices[i].sfx == RB4_AUDIO_TIRO2 ||
                 a->voices[i].sfx == RB4_AUDIO_TIRO3))
                tiros++;
        if (tiros >= 3) return;
    }
    /* v104: teto de 2 vozes do mesmo efeito e roubo sem
     * cortar sons importantes (vitoria/anjo/chave/porta/
     * chefe cansado/nivel). */
    {
        int iguais = 0;
        for (i = 0; i < RB4_AUDIO_MAX_VOICES; i++)
            if (a->voices[i].active && a->voices[i].sfx == sfx)
                iguais++;
        /* v139: trio de estrelas em sequencia ficava mudo
         * na 3a (efeito de 1,28 s, teto de 2 iguais). */
        /* v217: apito de 0,20 s acelera ate 0,06 s;
         * 4 vozes p/ nao cortar a contagem final. */
        if (iguais >= (sfx == RB4_AUDIO_BOOM_APITO ? 4 :
                       sfx == RB4_AUDIO_ESTRELA ? 3 : 2)) return;
    }
    {
        /* v136: som protegido novo nao e descartado se as 8
         * vozes forem protegidas: rouba a protegida mais
         * antiga. Nao-protegido segue sem roubar protegido. */
        int novo_prot = sfx == RB4_AUDIO_VITORIA ||
               sfx == RB4_AUDIO_ANJO || sfx == RB4_AUDIO_CHAVE ||
               sfx == RB4_AUDIO_PORTA ||
               sfx == RB4_AUDIO_CHEFE_CANSADO ||
               sfx == RB4_AUDIO_PORTA_FIM ||
               sfx == RB4_AUDIO_CHEFE5_CRASH ||
               sfx == RB4_AUDIO_CHEFE_GRRR ||
               sfx == RB4_AUDIO_NIVEL;
        Rb4AudioVoice *prot_velha = NULL;
        for (i = 0; i < RB4_AUDIO_MAX_VOICES; i++) {
            int prot;
            if (!a->voices[i].active) {
                voice = &a->voices[i];
                break;
            }
            prot = a->voices[i].sfx == RB4_AUDIO_VITORIA ||
                   a->voices[i].sfx == RB4_AUDIO_ANJO ||
                   a->voices[i].sfx == RB4_AUDIO_CHAVE ||
                   a->voices[i].sfx == RB4_AUDIO_PORTA ||
                   a->voices[i].sfx == RB4_AUDIO_CHEFE_CANSADO ||
                   a->voices[i].sfx == RB4_AUDIO_PORTA_FIM ||
                   a->voices[i].sfx == RB4_AUDIO_CHEFE5_CRASH ||
                   a->voices[i].sfx == RB4_AUDIO_CHEFE_GRRR ||
                   a->voices[i].sfx == RB4_AUDIO_NIVEL;
            if (prot) {
                if (!prot_velha || a->voices[i].seq < prot_velha->seq)
                    prot_velha = &a->voices[i];
                continue;
            }
            if (!voice || a->voices[i].seq < voice->seq)
                voice = &a->voices[i]; /* roubo: mais antiga */
        }
        if (!voice && novo_prot) voice = prot_velha;
    }
    if (!voice) return; /* tudo protegido e novo comum */
    voice->data = a->sfx[sfx];
    voice->frames = a->sfx_frames[sfx];
    voice->pos = 0;
    voice->seq = a->next_seq++;
    voice->sfx = sfx;
    voice->half = 0;
    voice->active = 1;
}

void rb4_audio_play_events(Rb4Audio *a, unsigned long long events)
{
    int i;
    if (!a) return;
    /* v169: o ciclo pl_jump1/2/3 e do motor (jump_variant
     * emite JUMP/JUMP2/JUMP3); o mixer realternava o bit 0 e
     * quebrava o ciclo (1 em 9 pulos era o pl_jump1, com
     * repeticoes 2,2/3,3). Bit 0 toca direto; JUMP2/JUMP3
     * caem no loop generico abaixo. */
    if (events & RB4_AUDIO_EV_PULO) {
        rb4_audio_play(a, RB4_AUDIO_PULO);
        events &= ~(1ULL << RB4_AUDIO_PULO); /* v142: mascara 64 bits; ~(unsigned) zerava eventos >=32 */
    }
    /* v99: tiro alterna bullet_fire_1/2/3, explosao boom/boom_boom. */
    if (events & (1ULL << RB4_AUDIO_TIRO)) {
        static const int shots[3] = { RB4_AUDIO_TIRO,
            RB4_AUDIO_TIRO2, RB4_AUDIO_TIRO3 };
        rb4_audio_play(a, shots[a->shot_seq % 3]);
        a->shot_seq++;
        events &= ~(1ULL << RB4_AUDIO_TIRO);
    }
    /* v204: pares da mesma onda original no mesmo passo
     * coalescem numa voz so (sem +6 dB): STOMP+ENEMY_DEATH
     * = box_boom, WIN+MEDAL = get_medal. Cada um sozinho
     * continua tocando pelo loop generico. */
    if ((events & (1ULL << RB4_AUDIO_PISADA)) &&
        (events & (1ULL << RB4_AUDIO_INIMIGO_MORTE)))
        events &= ~(1ULL << RB4_AUDIO_INIMIGO_MORTE);
    if ((events & (1ULL << RB4_AUDIO_VITORIA)) &&
        (events & (1ULL << RB4_AUDIO_MEDALHA)))
        events &= ~(1ULL << RB4_AUDIO_MEDALHA);
    if (events & (1ULL << RB4_AUDIO_EXPLOSAO)) {
        rb4_audio_play(a, (a->boom_seq++ % 2) ?
                       RB4_AUDIO_EXPLOSAO2 : RB4_AUDIO_EXPLOSAO);
        events &= ~(1ULL << RB4_AUDIO_EXPLOSAO);
    }
    for (i = 1; i < RB4_AUDIO_SFX_COUNT; i++)
        if (events & (1ULL << i))
            rb4_audio_play(a, i);
}

void rb4_audio_set_musica_mundo(Rb4Audio *a, int mundo)
{
    char path[640];
    Rb4File *f = NULL;
    long size = -1;
    int tries;
    if (!a || mundo < 0 || mundo > 17 || mundo == a->musica_mundo)
        return;
    /* v118: sem fallback musica.pcm (fora do pacote desde a
     * v117); falha marca o mundo p/ nao repetir fopen/frame. */
    for (tries = 0; tries < 1 && !f; tries++) {
        if (tries == 0) {
            /* v71: 0=menu 1..5=mundos 6=chefe 7=chefe3 10..17=cenas */
            static const char *const cenas[8] = {
                "intro1","boss1","boss2","boss3",
                "intro4","boss4","intro5","boss5" };
            if (mundo == 0)
                snprintf(path, sizeof(path), "%s/musica-menu.pcm", a->audio_dir);
            else if (mundo == 6)
                snprintf(path, sizeof(path), "%s/musica-chefe.pcm", a->audio_dir);
            else if (mundo == 7)
                snprintf(path, sizeof(path), "%s/musica-chefe3.pcm", a->audio_dir);
            else if (mundo >= 10)
                snprintf(path, sizeof(path), "%s/cena-%s.pcm",
                         a->audio_dir, cenas[mundo - 10]);
            else
                snprintf(path, sizeof(path), "%s/musica-mundo%d.pcm",
                         a->audio_dir, mundo);
        }
        f = rb4_fopen(path); /* v247: pacote ou solto */
        if (f) {
            size = rb4_fsize(f);
            if (size <= 0) {
                rb4_fclose(f);
                f = NULL;
                size = -1;
            }
        }
    }
    if (!f) {
        a->musica_mundo = mundo; /* v118: sem tempestade de IO */
        /* v119: sem musica_erro aqui: ele recusava o refill
         * da faixa atual ainda aberta e a musica morria em
         * <0,7 s; marcar o mundo ja evita repetir o fopen. */
        return; /* mantem a faixa atual */
    }
    /* v191: cena (10..17) pre-carrega a trilha inteira na
     * abertura (maior ~734k frames = 1,47 MB): zero refill/IO
     * no meio da cena. Buffer retido grow-only. */
    {
        uint32_t frames = (uint32_t)(size / 2);
        uint32_t need = RB4_AUDIO_MUSICA_BUF_FRAMES;
        if (mundo >= 10 && frames > need && frames <= 900000u)
            need = frames;
        a->musica_chunk_frames =
            (mundo >= 10 && frames <= 900000u) ? frames : 0;
        if (need > a->musica_cap_frames) {
            int16_t *nb = (int16_t *)realloc(
                a->musica, (size_t)need * sizeof(int16_t));
            if (nb) {
                a->musica = nb;
                a->musica_cap_frames = need;
            } else if (!a->musica) {
                rb4_fclose(f);
                a->musica_mundo = mundo;
                a->musica_erro = 1;
                return;
            } else {
                a->musica_chunk_frames = 0; /* streaming antigo */
            }
        }
    }
    if (!a->musica) {
        a->musica = (int16_t *)malloc(
            RB4_AUDIO_MUSICA_BUF_FRAMES * sizeof(int16_t));
        if (a->musica)
            a->musica_cap_frames = RB4_AUDIO_MUSICA_BUF_FRAMES;
        if (!a->musica) {
            rb4_fclose(f);
            /* v119: sem isto a plataforma repetia
             * fopen/fseek/ftell todo frame no pendrive. */
            a->musica_mundo = mundo;
            a->musica_erro = 1;
            return;
        }
    }
    if (a->musica_file)
        rb4_fclose((Rb4File *)a->musica_file);
    a->musica_file = f;
    rb4_audio_musica_setbuf(a, f);
    a->musica_frames = (uint32_t)(size / 2);
    a->musica_pos = 0;
    a->musica_half = 0;
    a->musica_buf_start = 0; a->musica_file_pos = 0xFFFFFFFFu;
    a->musica_buf_frames = 0;
    a->musica_next_frames = 0; /* v249: faixa nova, sem prefetch velho */
    rb4_audio_musica_refill(a, 0);
    a->musica_first = a->musica_buf_frames > 0 ? a->musica[0] : 0;
    a->loaded_mask |= RB4_AUDIO_LOADED_MUSICA;
    a->musica_erro = a->musica_buf_frames > 0 ? 0 : 1; /* v142: leitura falhou nao vira IO/amostra */
    a->musica_mundo = mundo;
}

void rb4_audio_suspend_stream(Rb4Audio *a)
{
    if (!a || !a->musica_file) return;
    rb4_fclose((Rb4File *)a->musica_file);
    a->musica_file = NULL;
    a->musica_erro = 1; /* sample vira silencio, sem refill */
    a->musica_buf_frames = 0;
    a->musica_file_pos = 0xFFFFFFFFu;
}

void rb4_audio_resume_stream(Rb4Audio *a)
{
    int mundo;
    if (!a || a->musica_file) return;
    mundo = a->musica_mundo;
    if (mundo < 0) mundo = 0;
    a->musica_mundo = -1; /* forca reabrir a mesma faixa */
    a->musica_erro = 0;
    rb4_audio_set_musica_mundo(a, mundo);
    /* v139: reabertura falhou sem stream: marca erro p/
     * sample nao tentar refill a cada amostra. */
    if (!a->musica_file) a->musica_erro = 1;
}

static float rb4_audio_ramp(float gain, float target, float step)
{
    if (gain < target) {
        gain += step;
        if (gain > target)
            gain = target;
    } else if (gain > target) {
        gain -= step;
        if (gain < target)
            gain = target;
    }
    return gain;
}

/* Soft clip: identidade ate 0,8; acima, curva racional com derivada
 * continua e assintota em 1,0.  Divisao so quando o pico passa de 0,8. */
static float rb4_audio_soft_clip(float x)
{
    float a = x < 0.0f ? -x : x;
    float t, y;
    if (a <= 0.8f)
        return x;
    t = (a - 0.8f) * 5.0f;          /* (a-0,8)/0,2 */
    y = 0.8f + 0.2f * (t / (1.0f + t));
    return x < 0.0f ? -y : y;
}

void rb4_audio_render(Rb4Audio *a, float *left, float *right)
{
    float musica_target, som_target;
    int i, v;

    if (!left || !right)
        return;
    if (!a) {
        memset(left, 0, RB4_AUDIO_FRAME_SAMPLES * sizeof(float));
        memset(right, 0, RB4_AUDIO_FRAME_SAMPLES * sizeof(float));
        return;
    }

    musica_target = a->musica_ligada ? a->musica_vol : 0.0f;
    som_target = a->som_ligado ? a->som_vol : 0.0f;

    /* som desligado e fade concluido: mata as vozes restantes */
    if (!a->som_ligado && a->som_gain == 0.0f) {
        for (v = 0; v < RB4_AUDIO_MAX_VOICES; v++)
            a->voices[v].active = 0;
    }

    for (i = 0; i < RB4_AUDIO_FRAME_SAMPLES; i++) {
        float l = 0.0f, r = 0.0f;

        a->musica_gain = rb4_audio_ramp(a->musica_gain, musica_target,
                                        RB4_AUDIO_MUSICA_RAMP);
        a->som_gain = rb4_audio_ramp(a->som_gain, som_target,
                                     RB4_AUDIO_SOM_RAMP);

        /* musica: avanca enquanto ligada ou durante o fade-out;
         * desligada com ganho 0 = posicao congelada (pausa) */
        if (a->musica && a->musica_frames > 0 &&
            (a->musica_ligada || a->musica_gain > 0.0f)) {
            uint32_t pos = a->musica_pos;
            uint32_t next = pos + 1 < a->musica_frames ? pos + 1 : 0;
            /* v247: caminho rapido sem chamada quando a
             * amostra ja esta no buffer (quase sempre);
             * fora dele, o sample de sempre (refill). */
            float cur = (!a->musica_erro &&
                         pos >= a->musica_buf_start &&
                         pos < a->musica_buf_start +
                                   a->musica_buf_frames)
                ? (float)a->musica[pos - a->musica_buf_start]
                : (float)rb4_audio_musica_sample(a, pos);
            float m;
            if (a->musica_half == 0) {
                m = cur;
                a->musica_half = 1;
            } else {
                /* ponto medio entre pos e next (upsample x2); no
                 * wrap do loop, next e a primeira amostra */
                float nxt = next == 0 ? (float)a->musica_first
                    : (!a->musica_erro &&
                       next >= a->musica_buf_start &&
                       next < a->musica_buf_start +
                                  a->musica_buf_frames)
                        ? (float)a->musica[next -
                                           a->musica_buf_start]
                        : (float)rb4_audio_musica_sample(a, next);
                m = 0.5f * (cur + nxt);
                a->musica_pos = next;
                a->musica_half = 0;
            }
            m *= a->musica_gain * RB4_AUDIO_INV_32768;
            l += m;
            r += m;
        }

        a->serra_gain = rb4_audio_ramp(
            a->serra_gain,
            a->som_ligado ? a->serra_level * 0.45f : 0.0f,
            1.0f / 4800.0f);
        if (a->serra && a->serra_frames > 0 &&
            a->serra_gain > 0.001f && a->som_gain > 0.0f) {
            float cur = (float)a->serra[a->serra_pos];
            float m = cur;
            if (a->serra_half) {
                uint32_t nxt = a->serra_pos + 1 < a->serra_frames
                                   ? a->serra_pos + 1 : 0;
                m = 0.5f * (cur + (float)a->serra[nxt]);
                a->serra_pos = nxt;
                a->serra_half = 0;
            } else a->serra_half = 1;
            m *= a->serra_gain * a->som_gain *
                 RB4_AUDIO_INV_32768;
            l += m;
            r += m;
        }
        a->esteira_gain = rb4_audio_ramp(
            a->esteira_gain,
            a->som_ligado ? a->esteira_level * 0.35f : 0.0f,
            1.0f / 4800.0f);
        if (a->esteira && a->esteira_frames > 0 &&
            a->esteira_gain > 0.001f && a->som_gain > 0.0f) {
            float cur = (float)a->esteira[a->esteira_pos];
            float m = cur;
            if (a->esteira_half) {
                uint32_t nxt = a->esteira_pos + 1 < a->esteira_frames
                                   ? a->esteira_pos + 1 : 0;
                m = 0.5f * (cur + (float)a->esteira[nxt]);
                a->esteira_pos = nxt;
                a->esteira_half = 0;
            } else a->esteira_half = 1;
            m *= a->esteira_gain * a->som_gain *
                 RB4_AUDIO_INV_32768;
            l += m;
            r += m;
        }
        if (a->som_gain > 0.0f) {
            float g = a->som_gain * RB4_AUDIO_INV_32768;
            for (v = 0; v < RB4_AUDIO_MAX_VOICES; v++) {
                Rb4AudioVoice *voice = &a->voices[v];
                if (!voice->active)
                    continue;
                if (voice->pos >= voice->frames) {
                    voice->active = 0;
                    continue;
                }
                {
                    float cur = (float)voice->data[voice->pos];
                    float m = cur;
                    if (voice->half) {
                        float nxt = voice->pos + 1 < voice->frames
                            ? (float)voice->data[voice->pos + 1] : 0.0f;
                        m = 0.5f * (cur + nxt);
                        voice->pos++;
                        voice->half = 0;
                    } else voice->half = 1;
                    l += m * g;
                    r += m * g;
                }
                if (voice->pos >= voice->frames)
                    voice->active = 0;
            }
        } else {
            /* ganho 0 (fade-in inicial ou som desligando): vozes
             * avancam em silencio para nao atrasar o efeito */
            for (v = 0; v < RB4_AUDIO_MAX_VOICES; v++) {
                Rb4AudioVoice *voice = &a->voices[v];
                if (!voice->active)
                    continue;
                if (voice->half) { voice->pos++; voice->half = 0; }
                else voice->half = 1;
                if (voice->pos >= voice->frames)
                    voice->active = 0;
            }
        }

        left[i] = rb4_audio_soft_clip(l);
        right[i] = rb4_audio_soft_clip(r);
    }
}

void rb4_audio_render_frame(Rb4Audio *a, float *frame)
{
    if (!frame)
        return;
    rb4_audio_render(a, frame, frame + RB4_AUDIO_FRAME_SAMPLES);
}

uint32_t rb4_audio_musica_frames(const Rb4Audio *a)
{
    return a ? a->musica_frames : 0;
}

uint32_t rb4_audio_musica_posicao(const Rb4Audio *a)
{
    return a ? a->musica_pos : 0;
}

int rb4_audio_vozes_ativas(const Rb4Audio *a)
{
    int i, n = 0;

    if (!a)
        return 0;
    for (i = 0; i < RB4_AUDIO_MAX_VOICES; i++)
        if (a->voices[i].active)
            n++;
    return n;
}
