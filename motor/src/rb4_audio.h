/*
 * rb4_audio.h - Mixer de audio portatil (C99) do port de Red Ball 4
 * para Xbox 360: musica de fundo em loop + efeitos, produzindo quadros
 * de 256 amostras estereo float a 48 kHz, prontos para os canais
 * front L/R do xex_audio (toolchain/xexkit/runtime/xex_audio.h).
 *
 * Arquivos esperados (gerados por motor/tools/converter_audio.py,
 * ver motor/AUDIO.md): PCM cru int16 big-endian, sem cabecalho.
 *   <base>/redball4/audio/musica.pcm   24000 Hz mono   (loop)
 *   <base>/redball4/audio/pulo.pcm     48000 Hz estereo
 *   <base>/redball4/audio/estrela.pcm  48000 Hz estereo
 *   <base>/redball4/audio/queda.pcm    48000 Hz estereo
 *   <base>/redball4/audio/vitoria.pcm  48000 Hz estereo
 *   <base>/redball4/audio/dano.pcm     48000 Hz estereo
 * O PPC e big-endian: as amostras sao lidas direto da memoria.
 * Em host little-endian (teste nativo) o byteswap e feito 1x na carga.
 * A musica e upsampleada x2 com interpolacao linear na mixagem.
 *
 * Integracao no loop Xbox (preencher varias vezes por quadro de video,
 * mantendo ~5 quadros na fila; fila curta estala - ver Audio.md):
 *   rb4_audio_set_musica(&audio, g.music_on);
 *   rb4_audio_set_som(&audio, g.sound_on);
 *   rb4_audio_play_events(&audio, rb4_take_audio_events(&g));
 *   while (xex_audio_queued() < 5) {
 *       float *f = xex_audio_next();
 *       if (!f) break;
 *       rb4_audio_render_frame(&audio, f); // f[0..255]=L, f[256..511]=R
 *       xex_audio_queue();
 *   }
 * Os toggles/eventos podem ser chamados todo quadro: sao baratos e
 * idempotentes.  Sem alocacao por quadro; custo por quadro baixo
 * (256 amostras, float simples, ate 8 vozes de efeito).
 *
 * Credito: sons do repositorio Unity_Red_Ball de Nguyen Khan
 * (WHKnightZ), uso autorizado para a versao de Xbox 360.
 */
#ifndef RB4_AUDIO_H
#define RB4_AUDIO_H

#include <stdint.h>

#define RB4_AUDIO_RATE          48000
#define RB4_AUDIO_FRAME_SAMPLES 256   /* mesmo quadro do xex_audio */
#define RB4_AUDIO_MAX_VOICES    8     /* efeitos simultaneos */
#define RB4_AUDIO_MUSIC_RATE    24000 /* taxa do musica.pcm */

/* Efeitos (indice em rb4_audio_play). */
enum {
    RB4_AUDIO_PULO = 0,   /* Jump.ogg    */
    RB4_AUDIO_ESTRELA,    /* Star.ogg    */
    RB4_AUDIO_QUEDA,      /* Fall.ogg    */
    RB4_AUDIO_VITORIA,    /* Win.ogg     */
    RB4_AUDIO_DANO,       /* Damage.ogg */
    RB4_AUDIO_PISADA,     /* inimigo derrotado */
    RB4_AUDIO_MOLA,       /* mola */
    RB4_AUDIO_CHECKPOINT, /* bandeira vermelha */
    RB4_AUDIO_CORACAO,    /* vida coletada */
    RB4_AUDIO_BOTAO,      /* botao/portao */
    RB4_AUDIO_CHEFE,      /* acerto no chefe */
    RB4_AUDIO_PULO2, RB4_AUDIO_PULO3, RB4_AUDIO_CHAVE,
    RB4_AUDIO_PORTA, RB4_AUDIO_EXPLOSAO, RB4_AUDIO_AGUA,
    RB4_AUDIO_AFOGAR, RB4_AUDIO_LASER, RB4_AUDIO_TIRO,
    RB4_AUDIO_RAIO, RB4_AUDIO_CHEFE_CANSADO, RB4_AUDIO_CLIQUE,
    RB4_AUDIO_PAUSA, RB4_AUDIO_GRAVIDADE, RB4_AUDIO_VELOCIDADE,
    RB4_AUDIO_ANJO, RB4_AUDIO_NIVEL, RB4_AUDIO_CHEFE_PULO,
    RB4_AUDIO_CAPACETE, RB4_AUDIO_NINJA, RB4_AUDIO_PORTA_FIM,
    RB4_AUDIO_INIMIGO_MORTE, RB4_AUDIO_NINJA_SOCO, RB4_AUDIO_MEDALHA,
    RB4_AUDIO_ESCADA, RB4_AUDIO_TELEPORTE, RB4_AUDIO_PRENSA,
    RB4_AUDIO_CORRENTE, RB4_AUDIO_LASER_LIGA, RB4_AUDIO_LASER_DESLIGA,
    RB4_AUDIO_PORTA_DESLIZA, RB4_AUDIO_RESET, RB4_AUDIO_CAIXA_QUEDA,
    RB4_AUDIO_CHEFE_GRRR, RB4_AUDIO_CHEFE5_CRASH, RB4_AUDIO_BOOM_BRAVO,
    RB4_AUDIO_DESPAUSA, RB4_AUDIO_TIRO2, RB4_AUDIO_TIRO3,
    RB4_AUDIO_EXPLOSAO2, /* v99 */
    RB4_AUDIO_TRIANGULO, /* v101 */
    RB4_AUDIO_BOOM_APITO, /* v217 flashlight_blink */
    RB4_AUDIO_MINOTAURO_VIU, /* v217 box_seeyou */
    RB4_AUDIO_TRISTE, /* v226 need_reset do Lucas */
    RB4_AUDIO_CHEFE_PULO_BOOM, /* v229 boss_jump_boom */
    RB4_AUDIO_SFX_COUNT
};

/* Bits de rb4_audio_play_events: mesmos valores de RB4_SFX_* em rb4.h,
 * entao a mascara de rb4_take_audio_events() pode ser passada direto.
 * O bit 4 (dano) fica reservado para quando o motor emitir o evento. */
enum {
    RB4_AUDIO_EV_PULO    = 1 << 0,
    RB4_AUDIO_EV_ESTRELA = 1 << 1,
    RB4_AUDIO_EV_QUEDA   = 1 << 2,
    RB4_AUDIO_EV_VITORIA = 1 << 3,
    RB4_AUDIO_EV_DANO    = 1 << 4,
    RB4_AUDIO_EV_PISADA  = 1 << 5,
    RB4_AUDIO_EV_MOLA    = 1 << 6,
    RB4_AUDIO_EV_CHECKPOINT = 1 << 7,
    RB4_AUDIO_EV_CORACAO = 1 << 8,
    RB4_AUDIO_EV_BOTAO   = 1 << 9,
    RB4_AUDIO_EV_CHEFE   = 1 << 10,
    RB4_AUDIO_EV_PULO2 = 1u << 11, RB4_AUDIO_EV_PULO3 = 1u << 12,
    RB4_AUDIO_EV_CHAVE = 1u << 13, RB4_AUDIO_EV_PORTA = 1u << 14,
    RB4_AUDIO_EV_EXPLOSAO = 1u << 15, RB4_AUDIO_EV_AGUA = 1u << 16,
    RB4_AUDIO_EV_AFOGAR = 1u << 17, RB4_AUDIO_EV_LASER = 1u << 18,
    RB4_AUDIO_EV_TIRO = 1u << 19, RB4_AUDIO_EV_RAIO = 1u << 20,
    RB4_AUDIO_EV_CHEFE_CANSADO = 1u << 21,
    RB4_AUDIO_EV_CLIQUE = 1u << 22, RB4_AUDIO_EV_PAUSA = 1u << 23,
    RB4_AUDIO_EV_GRAVIDADE = 1u << 24,
    RB4_AUDIO_EV_VELOCIDADE = 1u << 25, RB4_AUDIO_EV_ANJO = 1u << 26,
    RB4_AUDIO_EV_NIVEL = 1u << 27, RB4_AUDIO_EV_CHEFE_PULO = 1u << 28,
    RB4_AUDIO_EV_CAPACETE = 1u << 29, RB4_AUDIO_EV_NINJA = 1u << 30,
    RB4_AUDIO_EV_PORTA_FIM = 1u << 31
};

/* Bits de Rb4Audio.loaded_mask. */
enum {
    RB4_AUDIO_LOADED_MUSICA  = 1 << 0,
    RB4_AUDIO_LOADED_PULO    = 1 << 1,
    RB4_AUDIO_LOADED_ESTRELA = 1 << 2,
    RB4_AUDIO_LOADED_QUEDA   = 1 << 3,
    RB4_AUDIO_LOADED_VITORIA = 1 << 4,
    RB4_AUDIO_LOADED_DANO    = 1 << 5
};

typedef struct {
    const int16_t *data;   /* amostras estereo intercaladas */
    uint32_t frames;       /* total de frames do efeito */
    uint32_t pos;          /* frame atual */
    uint32_t seq;          /* ordem de disparo (rouba a mais antiga) */
    int active;
    int sfx;               /* indice RB4_AUDIO_* */
    int half;              /* upsample mono 24k -> 48k */
} Rb4AudioVoice;

typedef struct {
    /* Musica em streaming do arquivo (v6): buffer circular de
     * 512 KB relido sob demanda, em vez dos 8,6 MB residentes da
     * v4/v5. musica aponta para o buffer; musica_frames e o total
     * de frames do arquivo. Efeitos (~1 MB) ficam residentes. */
    int16_t *musica;                 /* buffer mono 24 kHz */
    uint32_t musica_frames;          /* total no arquivo */
    void *musica_file;               /* FILE* aberto (streaming) */
    void *musica_iobuf;              /* v77: buffer stdio 128 KB */
    uint32_t musica_buf_start;       /* frame do inicio do buffer */
    uint32_t musica_buf_frames;      /* frames validos no buffer */
    uint32_t musica_cap_frames;      /* v191: capacidade do buffer */
    uint32_t musica_chunk_frames;    /* v191: frames por refill */
    uint32_t musica_file_pos;        /* v81: proximo frame sequencial */
    int16_t *musica_next;            /* v249: proximo chunk (prefetch) */
    uint32_t musica_next_start;      /* frame do inicio do prefetch */
    uint32_t musica_next_frames;     /* frames validos no prefetch */
    int musica_erro;                 /* v81: refill falhou, sem retry */
    int musica_refill_pausado;       /* v90: sem IO de musica na carga */
    int16_t musica_first;            /* 1a amostra (loop/interp.) */
    char audio_dir[512];             /* pasta dos .pcm (troca de mundo) */
    int musica_mundo;                /* mundo da faixa atual (1..3) */
    int16_t *sfx[RB4_AUDIO_SFX_COUNT]; /* estereo 48 kHz */
    uint32_t sfx_frames[RB4_AUDIO_SFX_COUNT];
    unsigned loaded_mask;                 /* RB4_AUDIO_LOADED_* */

    /* estado da musica */
    uint32_t musica_pos;   /* frame atual (24 kHz) */
    int musica_half;       /* 0=amostra exata, 1=ponto medio interpolado */

    Rb4AudioVoice voices[RB4_AUDIO_MAX_VOICES];
    uint32_t next_seq;
    int jump_seq;          /* alterna pl_jump1/2/3 */
    int shot_seq, boom_seq; /* v99: alterna tiro/explosao */

    /* toggles e ganhos (rampas anti-clique aplicadas por amostra) */
    int musica_ligada;
    int som_ligado;
    float musica_vol;      /* volume alvo 0..1 (padrao 0,70) */
    float som_vol;         /* volume alvo 0..1 (padrao 0,95) */
    float musica_gain;     /* ganho atual (rampa ate o alvo) */
    float som_gain;
    /* v75: loop circular_saw por proximidade da serra */
    int16_t *serra; uint32_t serra_frames, serra_pos;
    int serra_half; float serra_level, serra_gain;
    /* v133: loop conveer original por proximidade da esteira */
    int16_t *esteira; uint32_t esteira_frames, esteira_pos;
    int esteira_half; float esteira_level, esteira_gain;
} Rb4Audio;

/* Carrega os .pcm de "<base_dir>/redball4/audio/" (mesmo padrao de
 * rb4_init: base "game:" no Xbox).  Arquivo ausente nao e fatal: o som
 * correspondente fica em silencio.  Retorna quantos sons carregaram
 * (0..6), ou -1 se os argumentos forem invalidos.  Comeca com musica
 * e som ligados, ganhos em 0 subindo em rampa (~15 ms de fade-in);
 * chame os setters com os toggles salvos antes do primeiro render. */
int rb4_audio_init(Rb4Audio *a, const char *base_dir);

/* Igual, mas audio_dir e a pasta que contem os .pcm diretamente. */
int rb4_audio_init_dir(Rb4Audio *a, const char *audio_dir);

/* Libera as amostras.  Seguro apos init parcial/falho e chamar 2x. */
void rb4_audio_free(Rb4Audio *a);

/* Liga/desliga a musica: fade-out de ~15 ms e pausa a posicao (retoma
 * de onde parou ao religar, com fade-in).  Idempotente. */
void rb4_audio_set_musica(Rb4Audio *a, int ligada);

/* Troca a faixa de fundo para a do mundo (1..3):
 * musica-mundo<N>.pcm, com fallback para musica.pcm. Streaming,
 * sem carregar a faixa inteira. Idempotente. */
void rb4_audio_set_musica_mundo(Rb4Audio *a, int mundo);

/* v121: fecha o stream de musica durante a carga de fase (sem
 * fread concorrente no pendrive nem FILE aberto na janela da
 * carga) e reabre a mesma faixa depois. Idempotente. */
/* v249: le o proximo chunk da musica para o buffer reserva
 * (chamar no tempo ocioso do pacer); o refill no meio do
 * quadro vira troca de ponteiro, sem IO do pendrive. */
void rb4_audio_prefetch(Rb4Audio *a);
void rb4_audio_suspend_stream(Rb4Audio *a);
void rb4_audio_resume_stream(Rb4Audio *a);

/* Liga/desliga os efeitos: fade-out de ~5 ms e mata as vozes;
 * disparos com o som desligado sao ignorados.  Idempotente. */
void rb4_audio_set_som(Rb4Audio *a, int ligado);

/* Volumes 0..1 (limitados a faixa).  Padroes: musica 0,70, som 0,95. */
void rb4_audio_set_volumes(Rb4Audio *a, float musica_vol, float som_vol);

/* v75: nivel 0..1 do loop da serra (circular_saw_loop original),
 * segue o toggle de som. Chamar todo quadro. */
void rb4_audio_set_serra(Rb4Audio *a, float nivel);
/* v133: nivel 0..1 do loop da esteira (conveer original). */
void rb4_audio_set_esteira(Rb4Audio *a, float nivel);

/* Dispara um efeito (RB4_AUDIO_*).  O mesmo efeito pode soar em
 * varias vozes ao mesmo tempo; com 8 vozes ocupadas, a mais antiga
 * e roubada.  Ignorado se o som estiver desligado ou nao carregado. */
void rb4_audio_play(Rb4Audio *a, int sfx);

/* Dispara todos os efeitos da mascara de eventos (RB4_AUDIO_EV_*). */
void rb4_audio_play_events(Rb4Audio *a, unsigned long long events);

/* Mixa 1 quadro: escreve RB4_AUDIO_FRAME_SAMPLES floats em left e em
 * right, com soft clip acima de 0,8 (saida sempre em [-1, 1]).
 * Sem alocacao. */
void rb4_audio_render(Rb4Audio *a, float *left, float *right);

/* Igual, direto num quadro do xex_audio_next(): L em frame[0..255],
 * R em frame[256..511]; os demais canais nao sao tocados (o xexkit
 * os mantem em silencio). */
void rb4_audio_render_frame(Rb4Audio *a, float *frame);

/* Diagnostico/teste. */
uint32_t rb4_audio_musica_frames(const Rb4Audio *a);   /* total (24 kHz) */
uint32_t rb4_audio_musica_posicao(const Rb4Audio *a);  /* atual (24 kHz) */
int rb4_audio_vozes_ativas(const Rb4Audio *a);

#endif /* RB4_AUDIO_H */
