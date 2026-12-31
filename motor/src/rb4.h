/*
 * rb4.h - Nucleo portatil (C99) do port de Red Ball 4 para Xbox 360.
 *
 * Sem nenhuma chamada especifica de console: a camada de plataforma
 * (Xbox/xexkit ou harness nativo) so precisa fornecer entrada, apresentar
 * o framebuffer 1280x720 e garantir que os arquivos estejam nos caminhos
 * esperados (redball4/assets/... e levels/redball4/world1/level01.json).
 *
 * Credito: baseado no repositorio Unity_Red_Ball de Nguyen Khan (WHKnightZ),
 * cujo uso para a versao de Xbox 360 foi autorizado pelo autor ao Lucas.
 */
#ifndef RB4_H
#define RB4_H

#include <stdint.h>
#include <stddef.h> /* v247: size_t do rb4_fread */

#define RB4_SCREEN_W 1280
#define RB4_SCREEN_H 720
/* Framebuffer real: 1280x720 (v4), igual a resolucao logica.
 * Historico: 720p sem caches + apresentacao 1080p = ~8 fps (v1);
 * 640x360 fluido mas borrado (v2); 960x540 com caches fluido, mas o
 * Lucas ainda achou a resolucao baixa e as bordas a 96% borradas (v3).
 * Na v4 os caches de camadas estaticas (spans) e o blend otimizado
 * permitem renderizar em 720p desenhando so os dinamicos por quadro;
 * a apresentacao nativa 1080p usa upscale 1,5x por padrao 2->3 px
 * (sem gather), e em saida 720p e copia 1:1. Full-bleed: imagem
 * nitida ate a borda, sem faixa desfocada nem margem de apresentacao. */
#define RB4_FB_W 1280
#define RB4_FB_H 720
#define RB4_FB_SCALE 1.0f
#define RB4_MAX_SPRITES 640
#define RB4_LEVEL_COUNT 75
#define RB4_WORLD_COUNT 5
#define RB4_LEVELS_PER_WORLD 15
#define RB4_MAX_LIVES 3
/* Medalhas por percentual de estrelas: 0=nenhuma 1=bronze 2=prata 3=ouro */
enum { RB4_MEDAL_NONE=0, RB4_MEDAL_BRONZE=1, RB4_MEDAL_SILVER=2, RB4_MEDAL_GOLD=3 };
#define RB4_BALL_COUNT 8
/* Personagem principal/padrao de fabrica (v14, pedido do Lucas):
 * a bola Vermelha classica, indice 0 da grade de Personagens
 * (ordem: vermelha, amarela, tomate, preta, basquete, futebol,
 * amora, laranja). Vale para save novo/ausente; escolha explicita
 * salva na aba Personagens continua sendo respeitada. */
#define RB4_DEFAULT_CHARACTER 0
#define RB4_MAX_SEGMENTS 2048
#define RB4_MAX_PLACEMENTS 720
#define RB4_MAX_COINS 128
#define RB4_MAX_ENEMIES 48
#define RB4_MAX_CRATES 12
#define RB4_MAX_SPRINGS 16
#define RB4_MAX_CHECKPOINTS 8
#define RB4_MAX_HEARTS 8
#define RB4_MAX_MOVING 16
#define RB4_MAX_HAZARDS 128
#define RB4_MAX_GATES 16
#define RB4_MAX_SWITCHES 16
#define RB4_MAX_CONVEYORS 16
#define RB4_MAX_SPECIALS 32
#define RB4_FIXED_DT (1.0f / 60.0f)
/* v79 (pedido do Lucas apos o video da v78): transicao de fase
 * 0,5 s mais lenta no total, distribuido de forma natural:
 * wipe-out 0,5->0,7 s, preto +0,1 s, wipe-in 0,5->0,7 s.
 * A carga continua sob o preto, apos a espera minima. */
#define RB4_TRANSITION_WIPE_OUT_S 0.70f
#define RB4_TRANSITION_BLACK_S 0.10f
#define RB4_TRANSITION_WIPE_IN_S 0.70f
/* Teto de passos por quadro: 15 passos = 250 ms simulados. Com o teto
 * antigo (5 = 83 ms), um quadro real de 125 ms (~8 fps) descartava
 * tempo e o jogo entrava em camera lenta. 15 acompanha quadros longos
 * sem espiral da morte (frame_dt e limitado a 0,25 s em rb4_update). */
#define RB4_MAX_STEPS_PER_FRAME 15
/* v248 (ideia do Lucas, igual aos jogos de GameCube travados):
 * trava de 30 fps estavel. O loop da plataforma continua a
 * 60 Hz (controle, simulacao em passos fixos de 1/60 e audio
 * todo quadro, mecanica identica), mas render+present so em
 * quadros alternados: a imagem fica 2 periodos na tela e o
 * custo de desenho/apresentacao cai pela metade, sem o
 * sobe-e-desce de fps que parecia travamento. Com o Guide
 * aberto apresenta todo quadro (a composicao do XAM pede
 * swap todo quadro). Pacer puro em ticks da time base:
 * deadline de cadencia 60 Hz por iteracao; atraso de menos
 * de 1 periodo mantem a fase, atraso maior ressincroniza
 * (sem rajada de quadros para recuperar). */
typedef struct {
    uint64_t deadline; /* proximo inicio de iteracao (ticks) */
    int parity;        /* 0 = renderiza/apresenta, 1 = pula */
    int started;
} Rb4FramePacer;
static inline void rb4_pacer_reset(Rb4FramePacer *p)
{
    p->deadline = 0;
    p->parity = 0;
    p->started = 0;
}
/* Espera (ticks) ate o inicio desta iteracao; avanca o
 * deadline. period = ticks de 1/60 s. */
static inline uint64_t rb4_pacer_wait(Rb4FramePacer *p,
                                      uint64_t now, uint64_t period)
{
    if (period == 0)
        return 0;
    if (!p->started) {
        p->started = 1;
        p->deadline = now + period;
        return 0;
    }
    if (now < p->deadline) {
        uint64_t wait = p->deadline - now;
        p->deadline += period;
        return wait;
    }
    if (now - p->deadline >= period)
        p->deadline = now + period; /* ressincroniza, sem rajada */
    else
        p->deadline += period;      /* mantem a fase */
    return 0;
}
/* 1 se esta iteracao renderiza/apresenta (30 fps); Guide
 * forca apresentacao todo quadro. */
static inline int rb4_pacer_present(const Rb4FramePacer *p, int guide)
{
    return guide || p->parity == 0;
}
static inline void rb4_pacer_advance(Rb4FramePacer *p, int guide)
{
    /* Guide: proxima iteracao fora dele apresenta de novo. */
    p->parity = guide ? 0 : (p->parity ^ 1);
}
/* v9 (pedido do Lucas): velocidade maxima de corrida +20% sobre a
 * v8. Na v8 o fator era 0,70 sobre a constante do level01.json
 * (maxHorizontalSpeed = 553,846 px/s), dando 387,7 px/s; a bola
 * ficou lenta demais no console, entao o fator sobe para
 * 0,70 x 1,20 = 0,84 (465,2 px/s), sem mexer em
 * aceleracao/pulo/gravidade. A aceleracao segue -10% (498,5)
 * desde a v8: com -30% nela a bola nao vence a subida da primeira
 * colina segurando para a direita (teste de travessia do terreno
 * inicial falha, trava em px~640), porque a componente da
 * gravidade na rampa supera a aceleracao reduzida. */
#define RB4_RUN_SPEED_FACTOR 0.8988f /* v155 Lucas: +7% sobre 0,84 */
/* v38 (Lucas): bola 6% maior; v155 (Lucas): mais 8% sobre
 * esse tamanho (fator 1,06 x 1,08 = 1,1448; supersede os
 * 7% da v149). Inimigo quadrado do mesmo tamanho da bola
 * (lado = diametro), como ele pediu.
 * Raio base 22,153846 -> 25,362. */
#define RB4_PLAYER_SIZE_FACTOR 1.1448f
#define RB4_PLAYER_RADIUS (22.153846f * RB4_PLAYER_SIZE_FACTOR)
#define RB4_SQUARE_SIZE (RB4_PLAYER_RADIUS * 2.0f)
#define RB4_RUN_ACCEL_FACTOR 0.90f

/* Versao de testes (pedido do Lucas a partir da v11): cada build sai
 * em duas variantes — normal e testes com todas as fases liberadas.
 * Compilar com -DRB4_TESTE_TUDO_LIBERADO=1 gera a variante de testes:
 * o seletor mostra as 45 fases sem cadeado e aceita entrar em
 * qualquer uma, independente do save. O progresso real
 * (unlocked_levels/medalhas) NAO e alterado pela flag: completar
 * fases continua desbloqueando e salvando normalmente, e o save
 * gravado pela versao de testes nao libera nada na normal. Ver
 * rb4_level_unlocked() e xbox/BUILD-XBOX.md ("duas variantes"). */
#ifndef RB4_TESTE_TUDO_LIBERADO
#define RB4_TESTE_TUDO_LIBERADO 0
#endif

/* v155 (ideia do Lucas p/ isolar o crash): variante que, ao
 * terminar a fase, volta ao seletor em vez de carregar a
 * proxima automaticamente (como a v40 fazia). Compilar com
 * -DRB4_FIM_VOLTA_SELETOR=1. Se esta nao crashar e a
 * automatica crashar, o erro esta na transicao automatica. */
#ifndef RB4_FIM_VOLTA_SELETOR
#define RB4_FIM_VOLTA_SELETOR 0
#endif

/* Idiomas das Configuracoes (v5): textos de menu/abas/pausa/fim. */
enum {
    RB4_LANG_PT = 0,
    RB4_LANG_ES = 1,
    RB4_LANG_EN = 2,
    RB4_LANG_COUNT = 3
};

typedef enum {
    RB4_STATE_MENU = 0,
    RB4_STATE_PERSONAGENS,
    RB4_STATE_CONFIG,
    RB4_STATE_SELETOR,
    RB4_STATE_JOGANDO,
    RB4_STATE_PAUSA,
    RB4_STATE_FIM,
    RB4_STATE_GAMEOVER,
    RB4_STATE_CENA /* v71: cena (intro/derrota de chefe) em quadros JPEG */
} Rb4State;

typedef struct {
    float axis;            /* -1..1 (analogico/direcional) */
    int jump_pressed;      /* borda do botao de pulo (A padrao, B alt.) */
    int jump_held;
    int left_pressed;
    int right_pressed;
    int up_pressed;
    int down_pressed;
    int up_held;           /* v104: escada (segurar cima/baixo) */
    int down_held;
    int confirm_pressed;   /* confirmar (A padrao, B alternativo) */
    int back_pressed;      /* voltar (B padrao, A alternativo) */
    int pause_pressed;     /* Start durante o jogo */
    int restart_pressed;   /* RB (na fase: reinicia) */
    int prev_world_pressed; /* LB (seletor: mundo anterior) */
    int next_world_pressed; /* RB (seletor: proximo mundo) */
} Rb4Input;

/* Eventos sonoros gerados pela simulacao; a plataforma consome a
 * mascara uma vez por quadro (rb4_take_audio_events) e dispara os
 * efeitos respeitando os toggles de musica/som. */
enum {
    RB4_SFX_JUMP = 1 << 0,
    RB4_SFX_STAR = 1 << 1,
    RB4_SFX_FALL = 1 << 2,
    RB4_SFX_WIN  = 1 << 3,
    RB4_SFX_DAMAGE = 1 << 4,
    RB4_SFX_STOMP = 1 << 5,
    RB4_SFX_SPRING = 1 << 6,
    RB4_SFX_CHECKPOINT = 1 << 7,
    RB4_SFX_HEART = 1 << 8,
    RB4_SFX_SWITCH = 1 << 9,
    RB4_SFX_BOSS_HIT = 1 << 10,
    /* v74: sons originais enviados pelo Lucas (Sounds.zip) */
    RB4_SFX_JUMP2 = 1u << 11,
    RB4_SFX_JUMP3 = 1u << 12,
    RB4_SFX_KEY = 1u << 13,
    RB4_SFX_DOOR = 1u << 14,
    RB4_SFX_EXPLOSION = 1u << 15,
    RB4_SFX_WATER = 1u << 16,
    RB4_SFX_DROWN = 1u << 17,
    RB4_SFX_LASER = 1u << 18,
    RB4_SFX_SHOT = 1u << 19,
    RB4_SFX_RAY = 1u << 20,
    RB4_SFX_BOSS_TIRED = 1u << 21,
    RB4_SFX_CLICK = 1u << 22,
    RB4_SFX_PAUSE = 1u << 23,
    RB4_SFX_GRAVITY = 1u << 24,
    RB4_SFX_SPEED = 1u << 25,
    RB4_SFX_ANGEL = 1u << 26,
    RB4_SFX_LEVEL = 1u << 27,
    RB4_SFX_BOSS_JUMP = 1u << 28,
    RB4_SFX_HELMET = 1u << 29,
    RB4_SFX_NINJA = 1u << 30,
    RB4_SFX_DOOR_END = 1u << 31,
    /* v98: sons reenviados pelo Lucas, ligados fase a fase */
    RB4_SFX_ENEMY_DEATH = 1ULL << 32,
    RB4_SFX_NINJA_PUNCH = 1ULL << 33,
    RB4_SFX_MEDAL = 1ULL << 34,
    RB4_SFX_STAIRS = 1ULL << 35,
    RB4_SFX_TELEPORT = 1ULL << 36,
    RB4_SFX_PRESS = 1ULL << 37,
    RB4_SFX_CHAIN = 1ULL << 38,
    RB4_SFX_LASER_ON = 1ULL << 39,
    RB4_SFX_LASER_OFF = 1ULL << 40,
    RB4_SFX_DOOR_SLIDE = 1ULL << 41,
    RB4_SFX_RESET = 1ULL << 42,
    RB4_SFX_ENEMY_FALL = 1ULL << 43, /* v182: box_fall = grito do INIMIGO caindo (box=inimigo no original), nao da caixa de madeira */
    RB4_SFX_BOSS_GRRR = 1ULL << 44,
    RB4_SFX_BOSS5_CRASH = 1ULL << 45,
    RB4_SFX_BOOM_ANGRY = 1ULL << 46,
    /* v99: un_pause, bullet_fire_2/3, boom (variantes) */
    RB4_SFX_UNPAUSE = 1ULL << 47,
    RB4_SFX_SHOT2 = 1ULL << 48,
    RB4_SFX_SHOT3 = 1ULL << 49,
    RB4_SFX_EXPLOSION2 = 1ULL << 50,
    RB4_SFX_TRIANGLE = 1ULL << 51, /* v101 boss5_triangle */
    RB4_SFX_BOOM_BEEP = 1ULL << 52, /* v217 flashlight_blink do Boombox */
    RB4_SFX_RAM_SEE_YOU = 1ULL << 53, /* v217 box_seeyou do Minotauro */
    RB4_SFX_SAD = 1ULL << 54, /* v226 need_reset do Lucas: bolinha triste */
    RB4_SFX_BOSS_JUMP_BOOM = 1ULL << 55 /* v229 boss_jump_boom: bate no chao */
};

typedef struct {
    char name[48];
    int w, h;
    int opaque;            /* todos os pixels com alfa 255 */
    uint32_t *px;          /* ARGB empacotado (A<<24|R<<16|G<<8|B), carregado 1x */
    uint32_t *scaled;      /* cache opcional ja no tamanho do framebuffer */
    int scaled_w, scaled_h;
    int content_x0, content_y0, content_x1, content_y1; /* v110 */
    int content_valid;     /* bbox de alfa>0 (blit girado pula cantos) */
    int is_water;          /* v206: cache do strstr("-water") do nome,
                              calculado 1x na criacao do slot (o slot
                              e zerado ao liberar, nome nunca muda) */
} Rb4Sprite;

/* Trecho horizontal homogeneo de uma linha do cache de um placement:
 * kind 0 = transparente (pular), 1 = opaco (memcpy), 2 = alfa (blend). */
typedef struct {
    short y;
    short x0, x1;
    unsigned char kind;
} Rb4Span;

typedef struct {
    float x1, y1, x2, y2;
    float minx, maxx, miny, maxy; /* v130: bbox pre-calculada na
                                   * carga (scans de colisao m4) */
    int is_bridge;         /* segmento da ponte de troncos (balanca) */
    float depth;           /* profundidade do desenho procedural (v10) */
    int kind;              /* 0=terreno 1=madeira 2=metal 3=gelo/pedra */
    int cat, mask;         /* v73: filtro Box2D (0 = esquema antigo) */
    int one_side;          /* v73: colide so por um lado (por cima) */
    int z;
} Rb4Segment;

/* Entidades das fases orientadas a dados (v10, 45 fases).
 * Coordenadas em px do mundo, y para baixo, tela 1280x720. */
enum {
    RB4_ENEMY_SQUARE = 0,  /* quadrado preto (1 pisada, img do Lucas) */
    RB4_ENEMY_BLACK = 1,   /* chifres/capacete de metal (2 pisadas) */
    RB4_ENEMY_FLY = 2,     /* voador senoidal */
    RB4_ENEMY_SPIKY = 3,   /* espinhoso: pisar tambem machuca */
    RB4_ENEMY_ROBOT = 4,   /* robo da fabrica (patrulha rapida) */
    RB4_ENEMY_NINJA = 5,   /* ninja saltador (mundos 1-2) */
    RB4_ENEMY_BOMB = 6,    /* bomba robo (mundo 3): explode ao pisar */
    RB4_ENEMY_ALIEN = 7,   /* alienigena (mundo 4): atira */
    RB4_ENEMY_BOOM = 8     /* explosivo (mundo 5) */
};
typedef struct {
    int type;
    float x, y;            /* centro atual */
    float init_x, init_y;
    float min_x, max_x;
    float speed;
    float speed0;          /* v216: velocidade base (Boombox 2x ao ver) */
    float w, h;
    float dir;
    float phase;
    int hp;
    int hp_max;            /* v71: hp inicial (reset) */
    int alive;
    float squash_t;        /* animacao de morte */
    float roll_deg;        /* v36: rotacao do quadrado rolando (graus) */
    float roll_base_deg;   /* v38: angulo no inicio do tombo atual */
    float roll_pivot_x;    /* v38: quina fixa do tombo (pivo) */
    float roll_ground_y;   /* v38: chao sob o pivo */
    float roll_pause;      /* v38: pausa assentado entre tombos */
    float vy;              /* v72: queda de lacaio que nasce no ar */
    int dropped;           /* v72: ja pousou (init_y<0 nas arenas) */
    /* v73: behavior/sprite original do JSON */
    int behavior;          /* RB4_BEHAVIOR_* */
    int sprite, sprite2;   /* indices ou -1 (sprite2 = sem capacete) */
    float draw_w, draw_h;  /* canvas inteiro do sprite */
    float draw_w2, draw_h2;
    float dx, dy;          /* ancora do canvas */
    float content_w, content_h, content_dx, content_dy;
    int z, flip_by_dir, stompable, patrol;
    float init_dir, home_y;
    int state;             /* maquina de estados do behavior */
    float t;               /* temporizador do behavior */
    float fuse_t;          /* bomb/boom: >0 = fusivel aceso */
    float explode_radius, fuse;
    int counted;           /* v73: ja contou p/ medalha (1a morte) */
    int shots_left;        /* alien: rajada restante */
    int shots_total;       /* v161D: laserShots do JSON (alien) */
    int ach_id;            /* v161D: achId original (0=nenhuma) */
    int is_minion;         /* v73p3: lacaio de chefe (nasce fora
                            * da tela, so entra na fase de lacaios) */
    float spawn_y;         /* y original (init_y muda ao pousar) */
    int behavior0, sprite0; /* originais (ram perde capacete) */
    float min_x0, max_x0;  /* v82: patrulha original (reset) */
    float phase_raw;       /* v123: phase do XML (boom m5) */
    float draw_w0, draw_h0;
} Rb4Enemy;
enum { RB4_BEHAVIOR_ROLL=0, RB4_BEHAVIOR_STATIC=1, RB4_BEHAVIOR_RAM=2,
       RB4_BEHAVIOR_ACH=3, RB4_BEHAVIOR_NINJA=4, RB4_BEHAVIOR_BOMB=5,
       RB4_BEHAVIOR_ALIEN=6, RB4_BEHAVIOR_BOOM=7 };

typedef struct {
    float x, y;            /* ancora (v73) / centro (antigo) */
    float w, h;
    float power;           /* velocidade vertical do impulso */
    float anim_t;
    int sprite; float draw_w, draw_h, dx, dy; int z; /* v73 */
    /* v161 frenteC: jumper dinamico (fase 14) -- mola com
     * corpo proprio ligado as rodas por revolute; body_idx
     * >=0 = carrinho-catapulta movel, sem disparo de mola. */
    float init_x, init_y, angle;
    int body_idx;
    char name[24];
} Rb4Spring;

typedef struct {
    float x, y;            /* base da bandeira vermelha */
    int active;
    int z;                 /* v73 */
} Rb4Checkpoint;

typedef struct {
    float x, y;
    int taken;
} Rb4Heart;

typedef struct {
    float x, y;            /* centro atual */
    float init_x, init_y;
    float w, h;
    float dx, dy;          /* deslocamento total do vai-e-vem */
    float period, phase;
    float prev_x, prev_y;
    int kind;              /* 0=madeira 1=metal */
} Rb4Moving;

enum { RB4_DEATH_NONE = 0, RB4_DEATH_SAW = 1, RB4_DEATH_LASER = 2,
       RB4_DEATH_ABYSS = 3, RB4_DEATH_WATER = 4, RB4_DEATH_OTHER = 5 };
enum { RB4_HAZARD_SPIKES = 0, RB4_HAZARD_LASER = 1, RB4_HAZARD_SAW = 2,
       RB4_HAZARD_PRESS = 3, RB4_HAZARD_LAVA = 4,
       RB4_HAZARD_WATER = 5 };
typedef struct {
    int type;
    float x, y, w, h;      /* retangulo atual (x,y = canto sup. esq.) */
    float init_x, init_y;
    float dx, dy;
    float period, phase, duty;
    /* v73: serra original girando */
    int sprite; float draw_w, draw_h, anchor_dx, anchor_dy;
    float cx, cy, init_cx, init_cy, min_x, max_x, speed, angle;
    float dir, init_dir;   /* v75: direcao da serra (phase do XML) */
    int z, spin;
} Rb4Hazard;

typedef struct {
    float x1, y1, x2, y2;
    float speed;           /* px/s empurrando o jogador */
    /* v73 */
    int z, button_id, on_by_default, on;
    float vis_x1, vis_x2, draw_h, repeat_x;
    int wheel_sprite;
    float wheel_angle; /* v126: angulo acumulado (sem salto liga/desliga) */
} Rb4Conveyor;

typedef struct {
    float x, y, w, h;
    int id;
    int open;
    float open_anim;       /* 0 fechado .. 1 aberto */
} Rb4Gate;

typedef struct {
    float x, y;            /* centro do botao */
    int id;
    int pressed;
} Rb4Switch;

typedef struct {
    float init_x, init_y, w, h;
    float x, y, vx, vy;
    float angle, ang_vel;  /* v50: caixa tomba/gira (fase 4) */
    int tip_dir;           /* v165: tombando sobre a quina (-1/0/1) */
    float tip_base;        /* v165: angulo da face de partida */
    float tip_charge;      /* v166: carga de empurrao p/ tombar */
    float tip_cooldown;    /* v166: sem re-tombar logo apos assentar */
    float tip_contact;     /* v184: contato empurrando durante o tombo */
    int water_sad_done;    /* v166: tristeza ja disparou p/ esta caixa */
    int grounded;
    /* v73: sprite/fisica originais */
    int sprite; float draw_w, draw_h, dx, dy; int z;
    float density, frc, rst; int cat, mask;
} Rb4Crate;


/* Mecanicas especiais v11 (tracadas dos panoramas dos videos). */
enum {
    RB4_SPECIAL_BOULDER = 0,  /* pedra grande empurravel */
    RB4_SPECIAL_CART = 1,     /* carrinho empurravel c/ plataforma */
    RB4_SPECIAL_SEESAW = 2,   /* gangorra/prancha basculante */
    RB4_SPECIAL_CATAPULT = 3, /* catapulta (vx,vy de lancamento) */
    RB4_SPECIAL_ZIPLINE = 4,  /* tirolesa x,y -> x2,y2 */
    RB4_SPECIAL_SWING = 5,    /* balanco pendurado (pivo x,y, len) */
    RB4_SPECIAL_WINDMILL = 6, /* pas giratorias-plataforma */
    RB4_SPECIAL_HAMMER = 7,   /* martelo giratorio (dano) */
    RB4_SPECIAL_LEVER = 8,    /* alavanca (id) */
    RB4_SPECIAL_DRAWBRIDGE = 9, /* ponte levadica (x2,y2,id) */
    RB4_SPECIAL_LOOP = 10,    /* loop circular (r) */
    RB4_SPECIAL_PLANK = 11,   /* prancha c/ suporte derrubavel:
                               * dobradica x,y (topo direito), w =
                               * comprimento, y2 = chao do vale,
                               * len = recuo do suporte da ponta */
    RB4_SPECIAL_RAMP = 12     /* v55: rampa fixa de um lado so
                               * (fase 5, Lucas: "ela nao e uma
                               * gangorra, e uma rampa"): x,y =
                               * base na grama, x2,y2 = ponta
                               * levantada; nao bascula */
};
typedef struct {
    int type;
    float x, y;            /* centro/pivo atual */
    float init_x, init_y;
    float x2, y2;          /* destino (tirolesa/ponte) */
    float w, h, r, len;
    float vx, vy;          /* lancamento (catapulta) ou velocidade */
    float period, phase;
    float angle, ang_vel;
    float t;               /* temporizador de estado */
    int id;
    int state;             /* 0 repouso 1 ativo/aberto */
    int grounded;
    /* v73: pedra/esfera original */
    int sprite; float draw_w, draw_h, dx, dy; int z;
    float density, frc, rst; int cat, mask;
} Rb4Special;

typedef struct {
    int present;
    int type;              /* 1/2/3 = chefe do mundo */
    float x, y, init_x, init_y;
    float min_x, max_x;
    float w, h;            /* colisao (fisica original) */
    float draw_w, draw_h, draw_dy; /* v72: arte aparada */
    float dir, speed;
    int hp, max_hp;
    float hurt_t;          /* invulneravel/piscando apos pisada */
    float state_t;
    int state;             /* 0 patrulha 1 investida 2 atordoado */
    int defeated;
    /* v73: sprite original + maquina de estados por mundo */
    int sprite, angry_sprite;
    int tired_sprite[10];  /* v75: bossN_tired original (-1 sem asset) */
    int anim_sprite[28];   /* v209 chefe 45: base/bravo/parado */
    float saw_t;           /* v218: relogio das serras (so movendo) */
    float canvas_w, canvas_h, draw_dx, dx, dy;
    int z, cat, mask;
    float vy, ground_y;
    int phase;             /* 0=3HP 1=lacaios/perigo 2=3HP finais */
    int minions_spawned;
    float action_t;
    float angle; /* v98: rolamento chefe 75 */
    int shots_left;
} Rb4Boss;

typedef struct {
    int sprite;            /* indice em sprites[] */
    float cx, cy;          /* centro em coordenadas do mundo (px) */
    float w, h;            /* tamanho de desenho (px) */
    float rot_deg;         /* rotacao em tela, sentido horario */
    int layer;             /* 0=fundo(parallax) 1=terreno 2=escada/ponte */
    int parallax;
    int is_bridge;         /* sprite da ponte: desenha com deflexao */
    float bridge_x0, bridge_x1; /* extensao da ponte no mundo (px) */
    /* Cache pre-renderizado no tamanho do framebuffer (escala e rotacao
     * ja aplicadas, uma unica vez na carga): por quadro e so copiar os
     * spans visiveis, sem gather nem matematica de rotacao. */
    uint32_t *cache;
    int cache_w, cache_h;
    float cache_ox, cache_oy; /* canto sup. esq. rel. ao centro (px logicos) */
    Rb4Span *spans;
    int span_count;
    int z;                 /* v71: ordem de desenho */
    int cache_shared;      /* v71: cache emprestado de outro placement */
    int hide_sensor;       /* v71: sensor (chave) que esconde o desenho */
    float repeat_x;        /* v73: >0 repete o tile clipado a w */
} Rb4Placement;

typedef struct {
    float x, y;
    int value;
    int taken;
    int z;                 /* v73 */
    int ach_id;            /* v161D: achId original (0=nenhuma) */
} Rb4Coin;


/* ---- v71: camada generica de corpos/juntas/sensores (dados originais) ---- */
#define RB4_MAX_BODIES 64
#define RB4_MAX_JOINTS 64
#define RB4_MAX_SENSORS 192
#define RB4_MAX_PROJECTILES 48
#define RB4_BODY_MAX_VERTS 16
enum { RB4_BODY_PLATFORM=0, RB4_BODY_CRATE=1, RB4_BODY_BOULDER=2,
       RB4_BODY_DOOR=3, RB4_BODY_BUTTON=4, RB4_BODY_LINK=5,
       RB4_BODY_WHEEL=6, RB4_BODY_HAMMER=7, RB4_BODY_GENERIC=8 };
typedef struct {
    int kind;
    float x, y, init_x, init_y;      /* centro (px do mundo) */
    float vx, vy, angle, ang_vel, init_angle;
    float w, h;                      /* desenho */
    float dx, dy;                    /* ancora do sprite (dx esq, dy baixo) */
    float radius;                    /* >0: circulo */
    float verts[RB4_BODY_MAX_VERTS][2]; int vert_count; /* local, px */
    int sprite;                      /* indice ou -1 */
    int dynamic;                     /* 0 estatico 1 cinematico 2 dinamico */
    int sensor, one_side, z;
    float density, friction;
    int id;                          /* ligacao botao/porta/check */
    int flag;                        /* v71: hold/exit/invert/control */
    float param1, param2, param3, param4; /* v71: delay/limites/etc */
    int state;                       /* porta aberta / botao apertado */
    float t;
    int grounded;
    float prev_x, prev_y, prev_angle;
    /* v73: contrato completo */
    char name[24];
    int cat, mask;
    float frc, rst, a_damp, l_damp;
    int np, no_draw, button_id;
    int system;            /* 0 nenhum 1 button 2 presser 3 auto */
    int hold, auto_cycle, alt_button_id, on_by_default;
    int control, check, is_exit, axis, invert;
    float orient, delay, limit_a_px, limit_b_px, phase_raw;
    int pressed;           /* contato atual (botao/presser) */
    int latched;           /* button permanente / presser ligado */
    float timer;           /* button timer (hold) restante */
    float cycle_t;         /* hide/hammer/lift: relogio do ciclo */
    int cycle_dir;
    float move_pos;        /* posicao ao longo do eixo (lift/hide) */
    int chain_moving;      /* v110: hide deslizando (som so na borda) */
    int presser_hold;      /* v110: presser aguardando sair da area */
} Rb4Body;
enum { RB4_JOINT_REVOLUTE=1, RB4_JOINT_PRISMATIC=2, RB4_JOINT_DISTANCE=3,
       RB4_JOINT_PULLEY=4, RB4_JOINT_GEAR=6, RB4_JOINT_ROPE=10,
       RB4_JOINT_WELD=8 };
typedef struct {
    int type, a, b;                  /* indices em bodies; -1 = mundo */
    float anchor_ax, anchor_ay, anchor_bx, anchor_by; /* locais */
    float axis_x, axis_y;            /* prismatica */
    float limit_a, limit_b; int has_limits;
    float motor_speed, motor_force; int has_motor;
    float max_len;                   /* corda/distancia */
    float rest_angle;                /* revolute: angulo relativo inicial */
    float rest_x, rest_y;            /* ancora no mundo (a=-1) */
    float rest_bx, rest_by;          /* v71: ancora no mundo (b=-1) */
    float ratio;                     /* v71: polia/engrenagem */
    /* v73 */
    int col, j1, j2;
    float max_length_a, max_length_b;
    float pulley_ax, pulley_ay, pulley_bx, pulley_by, pulley_const;
    float init_angle_a, init_angle_b;
    char a_name[24], b_name[24]; /* v161: jumper dinamico */
} Rb4Joint;
enum { RB4_SENSOR_THORN=0, RB4_SENSOR_WATER=1, RB4_SENSOR_PRECIPICE=2,
       RB4_SENSOR_GRAV=3, RB4_SENSOR_SPEED=4, RB4_SENSOR_KEY=5,
       RB4_SENSOR_TELEPORT=6, RB4_SENSOR_STAIRS=7, RB4_SENSOR_EMITTER=8,
       RB4_SENSOR_LASER=9, RB4_SENSOR_TRIANGLE=10 };
typedef struct {
    int kind;
    float x, y, w, h;                /* retangulo (canto sup. esq.) */
    float dir, power, period, phase, delay;
    float x2, y2;                    /* v71: fim do feixe (laser) */
    float vx, vy;                    /* v71: vetor (speed/emissor/limites) */
    float aux;                       /* v71: uso livre */
    int id, taken, state;
    float t;
    /* v73 */
    int z, button_id, on_by_default, on, burst;
    float rot, direct, speed_raw, to1, to2;
    float angle;           /* laser m3: angulo atual (graus) */
    int angle_dir;
    float pause_t;         /* v144: pausa no limite A (vx) */
    int burst_left;
    float burst_t;
    int burst_idx;         /* v111: indice do intervalo burst */
    int stairs_climbing;   /* v111: subindo/descendo (som) */
    int laser_sounded;     /* v130: som liga ja tocou perto */
    float beam_x1, beam_y1, beam_x2, beam_y2; /* v134 cache */
    float beam_angle, beam_sx, beam_sy; /* v135: chave do cache */
    int beam_valid, beam_on; /* feixe do update p/ o render */
    int poly_first, poly_count; /* indices em level.sensor_polys */
} Rb4Sensor;
typedef struct {
    float x, y, vx, vy;
    int alive, from_enemy;
    float t;
    int kind;              /* v73: 0 tiro 1 laser alien 2 pedra chefe */
    float radius, gravity;
    float terrain_grace; /* v133: emissor nasce atras da borda */
} Rb4Projectile;

/* ---- v73: estruturas do contrato (ESQUEMA-JSON-v73.md) ---- */
#define RB4_MAX_BODY_POLYS 256
#define RB4_MAX_SENSOR_POLYS 128
#define RB4_MAX_MASK_POLYS 32
#define RB4_MAX_VIEWPOINTS 16
#define RB4_MAX_PARTICLES 40
#define RB4_MAX_CONV_WHEELS 32
#define RB4_MAX_BUTTON_LINKS 8
typedef struct {
    int body, nv;
    float v[RB4_BODY_MAX_VERTS][2]; /* locais, px, sem rotacao */
} Rb4BodyPoly;
typedef struct {
    int sensor, nv;
    float v[RB4_BODY_MAX_VERTS][2]; /* absolutos, px */
    float mnx, mxx, mny, mxy; /* v146: bbox da carga */
} Rb4SensorPoly;
typedef struct {
    int nv, z;
    float v[RB4_BODY_MAX_VERTS][2];
} Rb4MaskPoly;
typedef struct { float x, f, cam_y, h_raw; } Rb4ViewPoint;
typedef struct {
    float x, y, draw_w, draw_h;
    int z, sprite;
} Rb4ParticlePoint;
typedef struct {
    int conv, is_roll, z;
    float x, y;
} Rb4ConvWheel;
typedef struct {
    int button_id, button_body, system; /* 1 button 2 presser 3 auto */
    int target_kind;       /* 0 none 1 door 2 platform 3 hammer
                              4 laser 5 conveer 6 lift */
    int target_body, target_sensor, target_conveyor;
    int hold;
    float orient, delay;
} Rb4ButtonLink;
typedef struct {
    int present, tile_mode, world;
    int back1_sprite, back2_sprite;
    float back1_w, back1_h, back1_parallax;
    float back2_w, back2_h, back2_parallax;
    int back1_anchor;      /* 0 top 1 bottom 2 tile */
    int back2_anchor;      /* 0 top 1 bottom 2 none */
    float tile_w, tile_h;
    uint32_t fill;
    /* v74: fundo pre-escalado 1x por fase (normal+espelhado de
     * back1/back2; tile usa o slot 0). Por quadro so spans
     * memcpy/blend, sem bilinear em tela cheia. */
    uint32_t *cache[4];
    Rb4Span *spans[4];
    int cache_w[4], cache_h[4], span_count[4];
} Rb4Background;

typedef struct {
    float width;
    float spawn_x, spawn_y;
    float goal_x, goal_y, goal_w, goal_h;
    int goal_hidden;       /* fim por saida lateral, sem bandeira
                            * desenhada (fase 2: sair a direita) */
    /* fisica (physics do level01.json) */
    float player_radius;
    float ground_accel, air_accel;
    float max_speed;
    float jump_velocity;
    float gravity;
    float terminal_velocity;
    float jump_buffer_s;
    float coyote_s;
    float parallax_factor;

    Rb4Segment segments[RB4_MAX_SEGMENTS];
    int segment_count;
    Rb4Placement placements[RB4_MAX_PLACEMENTS];
    int placement_count;
    Rb4Coin coins[RB4_MAX_COINS];
    int coin_count;
    float crate_init_x, crate_init_y, crate_w, crate_h;
    int has_crate;
    /* v10: entidades e metadados da fase */
    int id;                /* 1..45 */
    int world;             /* 1..3 */
    int procedural_terrain;/* desenha terreno a partir dos segmentos */
    float procedural_terrain_from_x; /* v15: so desenha segmentos
        com x2 alem deste x (0 = todos). Fase 2: a arte do print
        cobre x<2146 com fundo+terreno texturizados; o terreno
        procedural (textura nova de grama/terra) desenha so a
        segunda metade, sem cobrir a arte. */
    float bridge_x0, bridge_x1; /* extensao da ponte que balanca */
    Rb4Enemy enemies[RB4_MAX_ENEMIES];
    int enemy_count;
    int enemy_count_orig; /* v82: contagem do JSON (chefe 45 injeta) */
    Rb4Spring springs[RB4_MAX_SPRINGS];
    int spring_count;
    Rb4Checkpoint checkpoints[RB4_MAX_CHECKPOINTS];
    int checkpoint_count;
    Rb4Heart hearts[RB4_MAX_HEARTS];
    int heart_count;
    Rb4Moving moving[RB4_MAX_MOVING];
    int moving_count;
    Rb4Hazard hazards[RB4_MAX_HAZARDS];
    int hazard_count;
    Rb4Conveyor conveyors[RB4_MAX_CONVEYORS];
    int conveyor_count;
    Rb4Gate gates[RB4_MAX_GATES];
    int gate_count;
    Rb4Switch switches[RB4_MAX_SWITCHES];
    int switch_count;
    Rb4Crate crates[RB4_MAX_CRATES];
    int crate_count;
    Rb4Special specials[RB4_MAX_SPECIALS];
    int special_count;
    float height;          /* altura do mundo (fases verticais v11) */
    /* v71 */
    Rb4Body bodies[RB4_MAX_BODIES]; int body_count;
    int body_sleep[RB4_MAX_BODIES]; /* v105: cargo/andaime */
    Rb4Joint joints[RB4_MAX_JOINTS]; int joint_count;
    Rb4Sensor sensors[RB4_MAX_SENSORS]; int sensor_count;
    int goal_kind;         /* 0 bandeira 1 teleporte 2 porta c/ chaves */
    int keys_total;
    float origin_x, origin_y; /* frame original convertido */
    Rb4Boss boss;
    /* v73 */
    int schema_version;
    int player_z, player_cat, player_mask, goal_z;
    Rb4Background background;
    Rb4ViewPoint view_points[RB4_MAX_VIEWPOINTS]; int view_point_count;
    Rb4ButtonLink button_links[RB4_MAX_BUTTON_LINKS]; int button_link_count;
    Rb4BodyPoly body_polys[RB4_MAX_BODY_POLYS]; int body_poly_count;
    Rb4SensorPoly sensor_polys[RB4_MAX_SENSOR_POLYS]; int sensor_poly_count;
    Rb4MaskPoly mask_polys[RB4_MAX_MASK_POLYS]; int mask_poly_count;
    Rb4ParticlePoint particles[RB4_MAX_PARTICLES]; int particle_count;
    Rb4ConvWheel conv_wheels[RB4_MAX_CONV_WHEELS]; int conv_wheel_count;
} Rb4Level;

/* Callback de progresso da inicializacao (v6): a plataforma Xbox usa
 * para logar cada etapa com flush e apresentar uma tela de
 * carregamento entre as etapas pesadas. Na v4 o console travava em
 * tela preta antes do primeiro quadro, com o log parando no
 * cabecalho: a carga inteira (assets+caches) acontecia antes de
 * qualquer present, sem log intermediario. */
typedef void (*Rb4ProgressCb)(void *ctx, const char *stage,
                              int done, int total);

typedef struct {
    Rb4Level level;
    Rb4Sprite sprites[RB4_MAX_SPRITES];
    int sprite_count;
    uint32_t *fb;          /* framebuffer RB4_FB_W x RB4_FB_H ARGB, alocado 1x */
    char base_dir[256];    /* pasta dos assets (recarga de telas) */
    int screens_language;  /* idioma das telas cheias carregadas */
    int selector_world_loaded; /* mundo do seletor residente (-1=nenhum) */
    int selector_lang_loaded;
    int caches_next;       /* proximo placement sem cache (adiado) */
    Rb4ProgressCb progress_cb;
    void *progress_ctx;

    Rb4State state;
    int menu_sel;          /* 0=Personagens 1=Inicio 2=Configuracoes */
    int menu_intro_active; /* v169: animacao de abertura (so boot) */
    float menu_intro_t;    /* v169: relogio da abertura (s) */

    /* Personagens / Configuracoes (persistidos em redball4-save.txt) */
    int character;         /* bola escolhida 0..7 (sprite do jogador) */
    int char_cursor;       /* cursor na grade 4x2 da aba Personagens */
    int config_cursor;     /* 0=musica 1=som 2=controles 3=idioma */
    int music_on;
    int sound_on;
    int controls_alt;      /* 0=padrao (A pula/confirma, B volta)
                              1=alternativo (B pula/confirma, A volta) */
    int language;          /* RB4_LANG_PT/ES/EN (linha Idioma) */
    int save_dirty;        /* plataforma deve gravar o save */
    unsigned settings_version; /* sobe a cada mudanca (audio/controles) */
    unsigned long long audio_events; /* mascara RB4_SFX_* aguardando consumo */

    /* jogador */
    float px, py, vx, vy;
    float angle;           /* rotacao visual (rad) */
    int grounded;
    float prev_px, prev_py; /* posicao antes do subpasso */
    float coyote_timer;
    float jump_buffer_timer;
    float brake_release_t; /* v217: soltou correndo rapido */
    int beam2_lift_locked; /* v239: viga fase 2 caida c/ jogador
                              fora nao levanta mais nesta tentativa;
                              so reiniciar/respawn (v71_reset) rearma */

    /* caixa */
    float crate_x, crate_y, crate_vx, crate_vy;
    float crate_angle, crate_ang_vel;
    int crate_grounded;
    int crate_tip_dir;     /* v165: espelho do tombo da caixa */
    float crate_tip_base;
    float crate_tip_charge;   /* v166: espelho da carga de tombo */
    float crate_tip_cooldown; /* v166: espelho do cooldown */
    float crate_tip_contact;  /* v184: espelho do contato do tombo */
    float crate_density;      /* v191: espelho da densidade original */
    int crate_water_sad_done; /* v166: espelho da tristeza da agua */

    float cam_x, cam_y;
    float stairs_drop_t;   /* v110: descendo escada pelo topo */
    float stairs_drop_x0, stairs_drop_x1, stairs_drop_y;
    int stairs_hold;       /* v168: segurando na escada sem cima/baixo */
    int riding_special;    /* tirolesa/loop em curso (-1) */
    int loaded_level;      /* fase residente em g->level (1..45) */
    int base_sprite_count; /* sprites globais; acima = arte da fase */
    float respawn_x, respawn_y; /* spawn ou checkpoint ativo */
    float respawn_gravity; /* v128: gravidade do checkpoint (m4) */
    float invuln_t;        /* invulnerabilidade apos dano */
    float spawn_invuln_t;  /* v82: janela segura de spawn/respawn
                            * (esmagamento nao cancela esta) */
    float hurt_blink_t;    /* v81: piscar SO apos dano (nao spawn) */
    float drown_surface_y; /* v81: superficie da agua ao afogar */
    float conveyor_boost;  /* v81: embalo ao sair da esteira */
    float input_axis;      /* v161: eixo do quadro (empurrao) */
    int selector_retry;    /* v81: quadros p/ tentar seletor de novo */
    int screens_retry;     /* v81: idem telas de idioma */
    float level_t;         /* relogio da fase (mecanicas periodicas) */
    int standing_moving;   /* plataforma movel sob o jogador (-1) */
    /* Ponte: deflexao atual (px logicos, para baixo) e velocidade da
     * mola. O jogador sobre a ponte afunda o meio; ao sair, volta. */
    float bridge_y, bridge_vy;
    float time_s;          /* interno (sem HUD/tela de fim na v7) */
    int stars;
    int stars_total;       /* total de estrelas da fase atual */
    int lives;             /* coracoes restantes (v7) */
    int hide_hud;          /* provas de camera sem HUD (v20) */
    int current_level;     /* 1..45 */
    int unlocked_levels;   /* maior fase desbloqueada (1..45) */
    unsigned char medals[RB4_LEVEL_COUNT]; /* melhor medalha/fase */
    unsigned long long achievements; /* v161D: bit achId (1..63) */
    int last_medal;        /* medalha da conclusao mais recente */
    int selector_world;    /* 0..2 */
    int selector_cursor;   /* 0..14 na grade 5x3 */
    int selector_notice;   /* 0=nenhum 1=bloqueada 2=em breve */
    float selector_notice_t;
    int deaths;
    /* v71 */
    Rb4Projectile projectiles[RB4_MAX_PROJECTILES];
    int keys_have;
    int keys_gold, keys_regular;   /* v73: nao gastas, por cor */
    int keys_by_id[16];    /* v75: chaves por ID (1 azul, 2 verde, 10 dourada) */
    float door_open_at;    /* v112: level_t da ultima porta de chave */
    float door_open_x, door_open_y; /* v112: onde abriu */
    float drown_t;         /* v75: >0 afogando (animacao antes do game over) */
    /* v165 (Lucas): morte imediata por serra/laser/abismo/
     * agua, com animacao propria por tipo. death_kind guarda
     * o tipo (RB4_DEATH_*); death_t > 0 = animacao de morte
     * rodando (serra: anjo sobe + particulas brancas no
     * contato). Laser/abismo/agua: estrutura pronta, imagens
     * ainda nao enviadas. */
    int death_kind;
    int abyss_face;        /* v165: caindo no abismo sem volta */
    float death_t, death_x, death_y;
    float death_px[24], death_py[24], death_pvx[24], death_pvy[24];
    int expr_code;         /* v89/v95: estado de expressao atual */
    int jumped_air;        /* v165: no ar por pulo (sem cara de susto) */
    float sad_t;           /* v166: tristeza (caixa caiu na agua) */
    /* v166 (Lucas): particulas pretas ao derrotar inimigo */
    float blk_px[96], blk_py[96], blk_vx[96], blk_vy[96];
    float blk_life[96];
    int blk_head;
    float expr_start_t;    /* v89/v95: level_t da entrada no estado */
    float saw_near;        /* v75: 0..1 proximidade de serra (medo+som) */
    float conveyor_near;   /* v133: 0..1 proximidade de esteira ligada */
    int enemies_defeated;          /* v73: 1a morte de cada inimigo */
    int checkpoint_locked;         /* v73: checkpoint ativo (m1-m3) */
    float checkpoint_x;
    int boss_keys_have, boss_keys_active; /* v73: resgate fase 75 */
    float boss_key_x[3], boss_key_y[3];
    int boss_key_taken[3];
    float gravity_dir;     /* 1 normal, -1 invertida (mundo 4) */
    int scene_id;          /* 0..7 cena atual, -1 nenhuma */
    float scene_t;
    int scene_next_level;  /* fase apos a cena (intro) ou 0 */
    int scene_return;      /* 0 seletor 1 fim de fase */
    int boss_intro_t;
    int scenes_seen;       /* bitmask das intros ja vistas */
    int save_seq;          /* v136: sequencia do save (.bak novo) */      /* apresentacao do chefe (passos) */
    float flag_anim;       /* v78: relogio do wipe de fim de fase */
    int transition_stage;  /* v78: 0 wipe-out, 1 preto/carga */
    int transition_wait;   /* legado v78 (sem uso na v79) */
    float transition_black_t; /* v79: espera minima no preto (s) */
    float transition_reveal_t; /* v78: wipe-in na fase nova (s) */
    float level_title_t;   /* v78: "NIVEL NN" no topo (s restantes) */
    float confirm_flash_t; /* v78: verde breve ao confirmar (s) */
    int confirm_state;     /* v114: tela do verde */
    int confirm_cursor;    /* v103: cursor confirmado (verde fixo) */
    int confirm_pending;   /* v78: acao apos o verde (0=nenhuma) */
    int confirm_arg;       /* v78: alvo da acao pendente */
    int pause_cursor;      /* 0 continuar 1 reiniciar 2 fases 3 som */
    float accumulator;
} Rb4Game;

/* Carrega manifest+assets .argb e level01.json a partir de base_dir
 * (pasta que contem redball4/ e levels/). Retorna 0 em sucesso.
 * So as telas cheias do idioma salvo sao carregadas (as dos outros
 * idiomas sao recarregadas sob demanda ao trocar o idioma: na v5 as
 * 9 telas somavam 33 MB residentes). */
int rb4_init(Rb4Game *g, const char *base_dir);

/* Le um arquivo .argb para dst (exatamente expect bytes de pixels
 * [A,R,G,B]). Aceita o .argb cru (tamanho == expect) e a variante
 * leve comprimida sem perda: cabecalho "RB4Z" + tamanho original
 * (u32 big-endian) + Adler32 do original (u32 big-endian) + stream
 * zlib (deflate) do conteudo cru. A descompressao e conferida
 * (tamanho + Adler32); qualquer erro retorna -1 sem travar.
 * Retorna 0 em sucesso. Usado pelo motor e pela camada Xbox para
 * o primeiro quadro (menu) -- mesmo caminho nos dois. */
int rb4_load_argb_file(const char *path, void *dst, long expect);

/* v247: leitura de dados em pacotes (dados-sprites.pak,
 * dados-fases.pak, dados-audio.pak, dados-cenas.pak na
 * raiz do jogo) com fallback p/ arquivo solto. Mesmo
 * conteudo byte a byte; so muda onde os bytes moram. */
typedef struct Rb4File Rb4File;
Rb4File *rb4_fopen(const char *path);
long rb4_fsize(Rb4File *rf);
size_t rb4_fread(void *dst, size_t size, size_t nmemb, Rb4File *rf);
int rb4_fseek(Rb4File *rf, long offset, int whence);
long rb4_ftell(Rb4File *rf);
void rb4_fclose(Rb4File *rf);
int rb4_file_exists(const char *path);

/* Igual, com callback de progresso por etapa e opcao de adiar os
 * caches de placement (build um por quadro com rb4_build_next_cache,
 * ja com o menu na tela; sem cache o desenho cai no blit direto). */
int rb4_init_ex(Rb4Game *g, const char *base_dir,
                Rb4ProgressCb cb, void *ctx, int defer_caches);

/* Constroi o proximo cache de placement adiado; retorna quantos
 * ainda faltam (0 = todos prontos). */
int rb4_build_next_cache(Rb4Game *g);

void rb4_free(Rb4Game *g);

void rb4_reset_level(Rb4Game *g);
/* v140: expressoes do personagem atual residentes (boot/menu,
 * sem fopen na primeira entrada de fase). */
void rb4_preload_character_expressions(Rb4Game *g);
void rb4_start_level(Rb4Game *g);
/* v10: fases implementadas (1..45) e troca da fase residente.
 * rb4_load_level carrega levels/redball4/world<W>/level<NN>.json,
 * liberando a arte/caches da fase anterior (so a atual fica na
 * memoria). Retorna 0 em sucesso; em falha mantem a fase anterior
 * se possivel. rb4_level_implemented diz se a fase existe no jogo. */
int rb4_level_implemented(int level);
int rb4_load_level(Rb4Game *g, int level);
/* A fase aparece liberada no seletor? Normal: level <=
 * unlocked_levels (progresso do save). Variante de testes
 * (RB4_TESTE_TUDO_LIBERADO=1): todas as 45, sem tocar no save. */
int rb4_level_unlocked(const Rb4Game *g, int level);
/* v155: arena reutilizavel da arte da fase (sem malloc/free
 * grande na transicao). Pico de uso e fallbacks p/ malloc. */
long rb4_level_arena_highwater(void);
int rb4_level_arena_fallbacks(void);
/* v158: capacidade retida das arenas e estado da transitoria,
 * p/ log na plataforma (degradacao nao silenciosa). */
long rb4_level_arena_capacity(void);
long rb4_transient_capacity(void);
int rb4_transient_pinned(void);
int rb4_transient_fallbacks(void);
/* Medalha para pontos/total (v73: estrelas+inimigos):
 * 33-65% bronze, 66-99% prata, 100% ouro. */
int rb4_medal_for(int stars, int total);

/* Um passo fixo de simulacao (dt deve ser RB4_FIXED_DT). */
void rb4_step(Rb4Game *g, const Rb4Input *in, float dt);

/* Simulacao de um quadro: acumulador com teto de passos (sem espiral
 * da morte, mas acompanhando o tempo real ate 250 ms/quadro).
 * frame_dt e o tempo real do quadro. Nao renderiza. */
void rb4_update(Rb4Game *g, const Rb4Input *in, float frame_dt);

/* Quadro completo: rb4_update + renderizacao para g->fb. */
void rb4_frame(Rb4Game *g, const Rb4Input *in, float frame_dt);

void rb4_render(Rb4Game *g);
long rb4_parse_unknown_count(void); /* v191: tipos desconhecidos no parse (teste) */
long rb4_scene_decodes(void); /* v169: decodes de cena (teste/log) */
/* v191 (cenas travando): apresentacao direta do quadro da cena
 * (854x480) pela plataforma, sem ampliar p/ o fb 1280x720 antes
 * (nearest duplo 854->1280->1920). Com direct ligado, cena_render
 * nao escreve o fb; a plataforma apresenta rb4_scene_pixels. */
void rb4_scene_set_direct_present(int on);
int rb4_scene_frame(void); /* quadro atual da cena ou -1 */
const uint32_t *rb4_scene_pixels(int *w, int *h); /* NULL fora de cena */

/* Consome (le e limpa) a mascara de eventos sonoros pendentes. */
unsigned long long rb4_take_audio_events(Rb4Game *g);

/* Save de personagem/configuracoes (texto simples, uma chave por
 * linha). format escreve em buf e retorna o tamanho; parse aplica
 * valores validos e ignora o resto. load/store usam caminho completo;
 * arquivo ausente nao e erro fatal (load retorna 1, mantem padroes). */
int rb4_save_format(const Rb4Game *g, char *buf, int buf_len);
int rb4_save_parse(Rb4Game *g, const char *text);
int rb4_save_load(Rb4Game *g, const char *path);
int rb4_save_peek_seq(const char *path); /* v137 */
int rb4_save_store(const Rb4Game *g, const char *path);
const char *rb4_save_last_diag(void);
/* v193: ponto seguro p/ gravar o save sem hitch no gameplay
 * ativo: menus/pausa/game over, preto do wipe de fim de fase,
 * cena (pos-vitoria/intro) e wipe-in da fase nova. A plataforma
 * grava quando save_dirty && rb4_save_safe_point(g). */
int rb4_save_safe_point(const Rb4Game *g);

/* Retangulo de destino da apresentacao: full-bleed, 100% da janela.
 * Sem margem/faixa desfocada (queixa da v3): a protecao contra
 * overscan fica no posicionamento dos elementos importantes dentro
 * da area segura dos assets/HUD, nunca numa borda visivel. */
static inline void rb4_present_rect(int win_w, int win_h,
                                    int *dx, int *dy, int *dw, int *dh)
{
    *dx = 0;
    *dy = 0;
    *dw = win_w < 1 ? 1 : win_w;
    *dh = win_h < 1 ? 1 : win_h;
}

/* Utilidades expostas para testes/ferramentas. */
int rb4_sprite_index(const Rb4Game *g, const char *name);
int rb4_boombox_laser_on(const Rb4Enemy *e); /* v218 pisca c/ bips */
/* Altura da superficie de terreno mais alta em x (menor y) dentro de
 * [y_min,y_max]; retorna 1 se achou. */
int rb4_terrain_surface_y(const Rb4Game *g, float x, float y_min, float y_max,
                          float *out_y);
/* Deflexao da ponte (px logicos para baixo) na posicao x do mundo. */
float rb4_bridge_deflection(const Rb4Game *g, float x);

#endif /* RB4_H */
