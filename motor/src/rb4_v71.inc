/* rb4_v71.inc - camada generica de corpos/juntas/sensores/projeteis,
 * incluida por rb4.c. v73: contrato completo de
 * v73-work/ESQUEMA-JSON-v73.md (filtro Box2D, multi-poligono,
 * Button m2 vs Presser m3, pulley/gear/weld, sensorPolys, laser
 * com direct/phase e bloqueio, chaves consumidas por cor).
 * Esquema antigo (fase 1) mantem o comportamento anterior.
 *
 * Convencoes (flags de Rb4Body):
 *   flag&1  botao hold (timer)   flag&2  porta de saida m5
 *   flag&4  porta de botao       flag&8  plank/lift roteirizada
 *   flag&16 martelo/prensa       kind 7 = martelo (machuca)
 * Sensores: key id=10 dourada, id=1 regular; laser aux=1 segmento
 * (x,y)-(x2,y2) m4, aux=0 torre m3 (vx/vy = limites em graus).
 */

static int sensor_on(Rb4Game *g, Rb4Sensor *s);
static Rb4Joint *body_joint(Rb4Game *g, int idx, int type);
static int v73_schema(Rb4Game *g) { return g->level.schema_version >= 73; }

/* v169: gate de som pelo retangulo visivel do zoom atual --
 * fase 1 +30% (148..1133, 83..637), fases 2-75 +10%
 * (58..1222, 32..687). Os 6 sitios usavam o recorte do
 * zoom +20% da v165 (107..1174, 60..660): faixas visiveis
 * de 49/48/28/27 px ficavam mudas vendo o objeto. */
static int sfx_visivel(Rb4Game *g, float x, float y)
{
    if (g->current_level <= 1)
        return x >= g->cam_x + 148.0f && x <= g->cam_x + 1133.0f &&
               y >= g->cam_y + 83.0f && y <= g->cam_y + 637.0f;
    return x >= g->cam_x + 58.0f && x <= g->cam_x + 1222.0f &&
           y >= g->cam_y + 32.0f && y <= g->cam_y + 687.0f;
}

/* v170 (fase 13): jogador em contato de empurrao com o
 * carrinho caixa+rodas (perto e empurrando na direcao dele).
 * O teto de 150 px/s vale tambem no update_bodies: capar so
 * no contato (collide_player_bodies) nao bastava, a derivacao
 * PBD de velocidade e a ladeira da plataforma reaceleravam o
 * conjunto a ~500 px/s empurrando. Soltando o carrinho, ele
 * volta a rolar livre (sem teto).
 * v178 (frente B 2): teto generalizado p/ todo corpo
 * empurravel kind1 (cargo/box) e disco beam (radius>40):
 * beam empurrado no plano chegava a 424 px/s, contra 150
 * da caixa/cargo. Pedra grande ja tem alvo 110 (280 com
 * embalo de morro, decisao do Lucas) e esfera mantem o
 * alvo da rota da 43, com teto duro no update_specials.
 * Solto/ladeira sem empurrar continua livre (cargo da 66
 * desce com o jogador). */
static int body_pushable(const Rb4Body *b)
{
    return b->dynamic == 2 &&
           (b->kind == RB4_BODY_CRATE ||
            (b->kind == 0 && b->radius > 40.0f));
}
static int push_contact(Rb4Game *g, Rb4Body *b)
{
    float r = g->level.player_radius;
    Rb4Body *box = NULL;
    int i, bi = (int)(b - g->level.bodies);
    if (body_pushable(b)) box = b;
    else if (b->kind == RB4_BODY_WHEEL) {
        /* Contato medido no corpo kind1 do conjunto (a roda
         * da frente fica longe do jogador; medindo nela o
         * teto soltava e o conjunto reacelerava). */
        for (i = 0; i < g->level.joint_count && !box; i++) {
            Rb4Joint *jt = &g->level.joints[i];
            int oi = jt->a == bi ? jt->b :
                     jt->b == bi ? jt->a : -1;
            if (oi >= 0 && oi < g->level.body_count &&
                g->level.bodies[oi].kind == RB4_BODY_CRATE)
                box = &g->level.bodies[oi];
        }
    }
    if (!box) return 0;
    /* v192: empurrando de dentro do U (cargo fase 6) o
     * centro do jogador esta dentro da caixa: contato vale
     * com qualquer eixo, nao so eixo p/ o centro. */
    if (fabsf(g->px - box->x) < box->w * 0.5f &&
        fabsf(g->py - box->y) < box->h * 0.5f + r)
        return g->input_axis != 0.0f;
    if (g->input_axis * (box->x - g->px) <= 0.0f) return 0;
    return fabsf(g->px - box->x) < box->w * 0.5f + r + 48.0f &&
           fabsf(g->py - box->y) < box->h * 0.5f + r + 48.0f;
}
static int cable_disc_body(Rb4Game *g, Rb4Body *b);
static void push_cap(Rb4Game *g, Rb4Body *b)
{
    /* v193 (fase 13): conjunto disco do cabo cross+bridge
     * acelerava a 484 px/s empurrando (805 px em 2,7 s);
     * original ~10 s (~80-100 px/s). Teto 100 no conjunto,
     * sempre (so anda empurrado/carregando o jogador). */
    if (cable_disc_body(g, b)) {
        if (b->vx > 100.0f) b->vx = 100.0f;
        if (b->vx < -100.0f) b->vx = -100.0f;
        return;
    }
    /* v191: avaliado subir p/ 200 acompanhando a caixa, mas
     * quebrava o teto de empurrao aprovado (v170/v178:
     * beam/carrinho/cargo a 150). Mantido 150 sem overshoot;
     * pedra grande (special) mantem o alvo proprio de 110. */
    if (!push_contact(g, b)) return;
    if (b->vx > 150.0f) b->vx = 150.0f;
    if (b->vx < -150.0f) b->vx = -150.0f;
}
/* v178 (frente B 1): parede ingreme logo a frente do corpo
 * empurravel. Encostado nela, o incremento de empurrao do
 * contato recriava vx fantasma todo quadro (beam vx=17,
 * box1 vx=5 com posicao congelada), mesmo com a
 * reconciliacao no update_bodies. Sonda de 4 px: so bloqueia
 * se a parede esta a frente e o corpo ja encosta nela. */
static int body_wall_ahead(Rb4Game *g, Rb4Body *b, float dir)
{
    Rb4Level *lv = &g->level;
    float hw, hh;
    int i;
    if (!body_pushable(b)) return 0;
    if (b->radius > 40.0f && b->kind == 0) {
        hw = b->radius - 4.0f; hh = b->radius - 10.0f;
    } else {
        hw = b->w * 0.5f - 4.0f; hh = b->h * 0.5f - 10.0f;
    }
    if (hw < 4.0f || hh < 4.0f) return 0;
    for (i = 0; i < lv->segment_count; i++) {
        const Rb4Segment *s = &lv->segments[i];
        float sdx = fabsf(s->x2 - s->x1);
        float sdy = fabsf(s->y2 - s->y1);
        if (sdy < sdx * 0.8f) continue;
        /* v245 (Lucas video original fase 6): degrau do
         * terreno sob o cargo (segmento vertical curto
         * x4689 y720..733, topo abaixo do centro do
         * cargo) contava como parede a frente e zerava o
         * empurrao -- no fundo plano o carrinho nao andava
         * nem de dentro nem de fora, so derivava p/ tras.
         * No original ele empurra o carrinho com a caixa
         * ate a parede final. Degrau sob o centro nao e
         * parede; a parede final (topo bem acima) segue
         * barrando. Escopo: cargo da fase 6. */
        if (lv->id == 6 && strcmp(b->name, "cargo") == 0 &&
            (s->y1 < s->y2 ? s->y1 : s->y2) > b->y)
            continue;
        if (segment_intersects_rect(s, b->x + dir * 4.0f - hw,
                                    b->y - hh, hw * 2.0f, hh * 2.0f) &&
            segment_intersects_rect(s, b->x - hw, b->y - hh,
                                    hw * 2.0f, hh * 2.0f))
            return 1;
    }
    return 0;
}

/* Filtro Box2D: colide se (catA & maskB) && (catB & maskA).
 * Esquema antigo nao tem filtro: tudo colide como antes. */
static int filter_collide(Rb4Game *g, int cat_a, int mask_a,
                          int cat_b, int mask_b)
{
    if (!v73_schema(g)) return 1;
    return (cat_a & mask_b) != 0 && (cat_b & mask_a) != 0;
}
static int player_filter(Rb4Game *g, int cat, int mask)
{
    return filter_collide(g, g->level.player_cat, g->level.player_mask,
                          cat, mask);
}

/* Morte instantanea de 1 coracao (serra, prensa/esmagado,
 * laser, abismo, contato alien): perde 1 vida e volta ao
 * checkpoint (v242, Lucas 2026-12-27; agua idem, no
 * afogamento em step_gameplay). */
static void instant_death_kind(Rb4Game *g, int kind,
                               float contact_x, float contact_y)
{
    /* v109: serra/prensa/precipicio ignoram invuln de dano
     * (hurt_blink>0); protecao de spawn e de pisada em
     * bomba/alien (invuln sem hurt_blink) continua valendo. */
    if (g->state != RB4_STATE_JOGANDO || g->spawn_invuln_t > 0.0f ||
        g->death_t > 0.0f ||
        (g->invuln_t > 0.0f && g->hurt_blink_t <= 0.0f)) return;
    g->deaths++;
    g->death_kind = kind;
    /* v193: loop de serra/esteira e cara de medo nao congelam
     * durante a animacao de morte nem vazam no respawn. */
    g->saw_near = 0.0f;
    g->conveyor_near = 0.0f;
    g->abyss_face = 0;
    /* v143: dano neste mesmo passo (laser no fosso da 53) nao
     * soma segundo coracao, igual a queda fora do mundo;
     * invulneravel de dano antigo nao torna o fosso gratis. */
    /* v242 (Lucas 2026-12-27): abismo, serra, lago, laser
     * e esmagado perdem apenas 1 vida e voltam ao
     * checkpoint (supersede v226, abismo/agua = 3 vidas). */
    if (g->hurt_blink_t < 1.40f) g->lives--;
    /* v169: 1 som principal por tipo de morte (antes pilha
     * queda+dano+anjo, laser com 4 sons, e o abismo soava
     * diferente conforme o caminho). Serra=dano+anjo,
     * laser=laser (emitido no contato)+anjo,
     * abismo=queda+anjo, demais=dano (+anjo no game over,
     * abaixo). Sons aprovados intocados, so sem empilhar. */
    if (kind == RB4_DEATH_ABYSS)
        g->audio_events |= RB4_SFX_FALL;
    else if (kind == RB4_DEATH_LASER)
        g->audio_events |= RB4_SFX_LASER; /* mascara coalesce
            com o do contato: 1 som so */
    else
        g->audio_events |= RB4_SFX_DAMAGE;
    if (kind == RB4_DEATH_SAW || kind == RB4_DEATH_LASER ||
        kind == RB4_DEATH_ABYSS) {
        /* v165 (Lucas): serra = anjo com asas sobe voando um
         * pouco + particulas brancas onde encostou na serra.
         * Quadros enviados por ele (rb4-morte-serra-0..3);
         * respawn/game over so no fim da animacao
         * (step_gameplay). Som de anjo sempre nesta morte. */
        int i, fi;
        char nm[32];
        g->audio_events |= RB4_SFX_ANGEL;
        /* v202 (Lucas): animacao do anjo mais rapida:
         * 0,9 s (v200/v201: 1,1 s). */
        g->death_t = kind == RB4_DEATH_SAW ? 0.9f : 0.9f;
        g->death_x = g->px;
        g->death_y = g->py;
        if (kind == RB4_DEATH_SAW) {
            for (fi = 0; fi < 4; fi++) {
                snprintf(nm, sizeof(nm), "rb4-morte-serra-%d", fi);
                ensure_sprite(g, nm, 141, 124);
            }
        } else if (kind == RB4_DEATH_LASER) {
            for (fi = 0; fi < 3; fi++) {
                snprintf(nm, sizeof(nm), "rb4-morte-laser-%d", fi);
                ensure_sprite(g, nm, 83, 83);
            }
        } else {
            ensure_sprite(g, "rb4-morte-abismo-0", 120, 120);
        }
        for (i = 0; i < 24; i++) {
            float ang = (float)i * 2.39996f; /* espiral dourada */
            float spd = 40.0f + (float)(i % 6) * 22.0f;
            g->death_px[i] = contact_x;
            g->death_py[i] = contact_y;
            g->death_pvx[i] = cosf(ang) * spd;
            g->death_pvy[i] = sinf(ang) * spd - 50.0f;
        }
        if (kind != RB4_DEATH_ABYSS) g->vx = g->vy = 0.0f;
        return;
    }
    if (g->lives <= 0) g->audio_events |= RB4_SFX_ANGEL; /* v104 */
    if (g->lives > 0) {
        respawn_after_fall(g);
        g->state = RB4_STATE_JOGANDO;
    } else {
        g->lives = 0;
        g->state = RB4_STATE_GAMEOVER;
    }
}
static void instant_death(Rb4Game *g)
{
    instant_death_kind(g, RB4_DEATH_OTHER, g->px, g->py);
}

/* Explosao bomb/boom: dano -1 coracao dentro do raio, com
 * knockback proporcional a proximidade. Fora do raio, nada. */
static void explode_at(Rb4Game *g, float x, float y, float radius)
{
    float dx = g->px - x, dy = g->py - y;
    if (dx * dx + dy * dy < 1250.0f * 1250.0f)
        g->audio_events |= RB4_SFX_EXPLOSION; /* v106 perto */
    float d = sqrtf(dx * dx + dy * dy);
    if (d <= radius)
        damage_player(g, dx < 0.0f ? -1.0f : 1.0f);
    /* v138: empate no golpe final do chefe 45 -- game over
     * vence (regra v136). Sem isto, cena_iniciar trocava o
     * estado e o jogador avancava sem salvar medalha/
     * desbloqueio. Chefe fica com hp=1, nao derrotado. */
    if (g->state == RB4_STATE_GAMEOVER) return;
    /* v98: robo-bomba explode no chefe 45 (unico dano dele). */
    if (g->level.world == 3 && g->level.boss.present &&
        !g->level.boss.defeated && g->level.boss.phase == 2 &&
        g->level.boss.hurt_t <= 0.0f) {
        Rb4Boss *b = &g->level.boss;
        float bx = b->x - x, by = b->y - y;
        if (bx * bx + by * by <= (radius + 70.0f) * (radius + 70.0f)) {
            b->hp--;
            b->hurt_t = 1.5f;
            b->state = 2; /* v207: olhos amarelos apos a bomba */
            b->state_t = 0.0f;
            g->audio_events |= RB4_SFX_BOSS_HIT;
            if (b->hp <= 0) {
                int cena;
                b->defeated = 1;
                cena = cena_boss_da_fase(g->level.id);
                finish_level(g); /* v104: salva antes da cena */
                if (cena >= 0) cena_iniciar(g, cena, 0, 2);
            }
        }
    }
}

static void v71_reset(Rb4Game *g, int full)
{
    Rb4Level *lv = &g->level;
    int i;
    g->stairs_drop_t = 0.0f; /* v110 */
    g->stairs_hold = 0; /* v168 */
    g->beam2_lift_locked = 0; /* v239: restart/respawn rearma a viga */
    for (i = 0; i < lv->body_count; i++) {
        Rb4Body *b = &lv->bodies[i];
        b->x = b->prev_x = b->init_x;
        b->y = b->prev_y = b->init_y;
        b->angle = b->prev_angle = b->init_angle;
        b->vx = b->vy = b->ang_vel = 0.0f;
        b->t = 0.0f; b->grounded = 0;
        b->pressed = 0; b->timer = 0.0f;
        b->chain_moving = 0; b->presser_hold = 0; /* v110 */
        if (full) {
            b->state = 0; b->latched = 0;
            b->cycle_t = 0.0f; b->cycle_dir = 0; b->move_pos = 0.0f;
        } else if ((b->flag & 16) || (b->flag & 8) ||
                   /* v103: hide (flag 0, motor prismatico) tambem
                    * reseta move_pos no respawn (snap 26/27/29). */
                   (body_joint(g, i, RB4_JOINT_PRISMATIC) &&
                    body_joint(g, i, RB4_JOINT_PRISMATIC)->has_motor)) {
            /* v82: respawn reseta ciclo de prensa/lift/hide
             * (posicao ja voltava ao init; cycle/move_pos velhos
             * faziam o corpo "snapar" e a prensa nascer em fase
             * aleatoria sobre o spawn). Porta/botao latched ficam. */
            b->cycle_t = 0.0f; b->cycle_dir = 0; b->move_pos = 0.0f;
        }
        /* v193: martelo de alavanca rearma no respawn/reset */
        if (b->kind == RB4_BODY_HAMMER && !(b->flag & 16))
            b->state = 0;
        if (!full && (strcmp(b->name, "motorPlane") == 0 ||
                      strcmp(b->name, "basket") == 0 ||
                      strncmp(b->name, "cargo", 5) == 0))
            b->state = 0; /* v104/v105: nao foge vazio apos respawn */
        if (strcmp(b->name, "plane1") == 0 && b->w > 120.0f) {
            b->move_pos = 0.0f; /* v191: curso do andaime */
            b->param1 = 0.0f; b->param2 = 0.0f; b->t = 0.0f;
        }
        if (!full && b->kind == RB4_BODY_DOOR && (b->flag & 4) &&
            !b->latched)
            b->state = 0; /* v104: porta temporizada coerente */
        /* Respawn: porta de chave aberta, botao permanente e
         * presser continuam como estavam (chave ja foi consumida;
         * fechar de novo prenderia o jogador). */
    }
    for (i = 0; i < lv->sensor_count; i++) {
        Rb4Sensor *s = &lv->sensors[i];
        if (full) {
            s->taken = 0;
            s->on = s->on_by_default;
            /* v127: lasers da varredura do chefe 60 voltam
             * para fora da arena no restart/game over. */
            if (s->kind == RB4_SENSOR_LASER && s->aux > 0.5f &&
                s->vy != 0.0f) {
                s->x = s->x2 = s->vx;
                s->vx = s->vy = 0.0f;
            }
        }
        /* v82: angulo de laser volta ao inicial tambem no respawn. */
        /* v118: varredura nasce em rot (era vx, limite
         * inferior: fase deslocada nas 31/32/33/35). */
        s->angle = s->rot;
        s->angle_dir = s->direct < 0.0f ? -1 : 1;
        s->pause_t = 0.0f; /* v144 */
        /* v103: laser fixo ja ligado nasce state=1, sem
         * laser_on espurio no spawn/respawn (52/53/54/59).
         * v110: idem varredura m3 (aux=0) ja ligada pelo
         * presser: spawn 44 e checkpoints 31/33/35/43 nao
         * emitem laser_on espurio ao renascer. */
        s->state = (s->kind == RB4_SENSOR_LASER &&
                    (s->aux == 1 || s->aux == 0) &&
                    sensor_on(g, s)) ? 1 : 0;
        s->laser_sounded = s->state; /* v130 */
        s->t = 0.0f;
        s->burst_left = 0;
        s->burst_t = 0.0f;
        s->burst_idx = 0;      /* v111 */
        s->stairs_climbing = 0; /* v111 */
        s->beam_valid = 0; s->beam_on = 0; /* v135: sem feixe velho no respawn */
    }
    for (i = 0; i < lv->conveyor_count; i++)
        if (full) {
            lv->conveyors[i].on = lv->conveyors[i].on_by_default;
            lv->conveyors[i].wheel_angle = 0.0f; /* v127 */
        }
    for (i = 0; i < RB4_MAX_PROJECTILES; i++) g->projectiles[i].alive = 0;
    if (full) {
        g->keys_have = 0;
        g->keys_gold = 0;
        g->keys_regular = 0;
        memset(g->keys_by_id, 0, sizeof(g->keys_by_id));
        g->enemies_defeated = 0;
        g->checkpoint_locked = 0;
        g->boss_keys_have = 0;
        g->boss_keys_active = 0;
        for (i = 0; i < 3; i++) g->boss_key_taken[i] = 0;
    }
    g->gravity_dir = 1.0f;
    g->boss_intro_t = (full && lv->boss.present && lv->id >= 15) ? 90 : 0;
    /* v191 (fase 10: quadrados do swing subindo sozinhos):
     * o spawn fica ~112 px abaixo do topo inclinado do swing
     * e o assentamento puxava o quadrado para cima durante a
     * patrulha. Assenta ja no reset sobre o topo do swing;
     * depois ele so acompanha a inclinacao andando. */
    for (i = 0; i < lv->enemy_count; i++) {
        Rb4Enemy *e = &lv->enemies[i];
        int bi;
        if (e->type != RB4_ENEMY_SQUARE || !e->patrol) continue;
        for (bi = 0; bi < lv->body_count; bi++) {
            Rb4Body *b = &lv->bodies[bi];
            float ground;
            if (strncmp(b->name, "swing", 5) != 0) continue;
            if (fabsf(e->x - b->x) > b->w * 0.5f + 40.0f)
                continue;
            ground = enemy_ground_y(g, e);
            if (ground < e->y + e->h * 0.5f - 36.0f &&
                ground > e->y + e->h * 0.5f - 170.0f) {
                e->y = ground - e->h * 0.5f;
                e->init_y = e->y;
                e->home_y = e->y;
                e->roll_ground_y = ground;
            }
            break;
        }
    }
}

/* ---- chaves por cor, consumidas na porta ---- */
static int v71_door_open(Rb4Game *g, const Rb4Body *b)
{
    (void)g;
    if (b->kind != RB4_BODY_DOOR) return 0;
    return b->state != 0;
}

static int v71_goal_open(Rb4Game *g)
{
    int i, any = 0;
    for (i = 0; i < g->level.body_count; i++) {
        Rb4Body *b = &g->level.bodies[i];
        if (b->kind == RB4_BODY_DOOR && (b->flag & 2)) {
            any = 1;
            if (v71_door_open(g, b)) return 1;
        }
    }
    if (!any) return g->keys_have >= g->level.keys_total;
    return 0;
}

/* v82: linha jogador->porta cruza terreno solido? (porta nao
 * abre atraves de parede/piso so por proximidade). */
static int door_blocked_by_terrain(Rb4Game *g, float tx, float ty)
{
    Rb4Level *lv = &g->level;
    float dx = tx - g->px, dy = ty - g->py;
    int i;
    for (i = 0; i < lv->segment_count; i++) {
        Rb4Segment *sg = &lv->segments[i];
        float ex, ey, den, t, u;
        if (sg->one_side) continue;
        ex = sg->x2 - sg->x1; ey = sg->y2 - sg->y1;
        den = dx * ey - dy * ex;
        if (fabsf(den) < 0.0001f) continue;
        t = ((sg->x1 - g->px) * ey - (sg->y1 - g->py) * ex) / den;
        u = ((sg->x1 - g->px) * dy - (sg->y1 - g->py) * dx) / den;
        if (t > 0.05f && t < 0.85f && u > 0.0f && u < 1.0f)
            return 1;
    }
    return 0;
}

/* Jogador encostou numa porta de chave fechada: se tem as chaves
 * da cor certa, consome e abre para sempre. Saida (flag2/isExit)
 * consome 1 dourada; interna consome `check` regulares. */
static void try_open_key_doors(Rb4Game *g)
{
    Rb4Level *lv = &g->level;
    float r = lv->player_radius;
    int i, ncand = 0;
    /* v128: candidatas em ordem de distancia; antes so a mais
     * proxima era tentada e, se ela estivesse bloqueada ou sem
     * a chave da cor, nenhuma outra abria (lia como softlock
     * com a chave na mao, sintoma das 64/65). Continua 1 porta
     * por vez + trava de 2 s da v112. */
    int cand[RB4_MAX_BODIES];
    float cand_d[RB4_MAX_BODIES];
    /* v112: 1 porta de chave por vez de verdade -- as
     * empilhadas da 73 abriam em frames seguidos. */
    if (g->level_t < g->door_open_at + 2.0f &&
        fabsf(g->px - g->door_open_x) < 90.0f &&
        fabsf(g->py - g->door_open_y) < 90.0f) return;
    /* v103: so a porta mais proxima por vez, distancia ao
     * retangulo (fase 73: 3 portas empilhadas abriam juntas
     * e consumiam 3 chaves encostando na do meio). */
    for (i = 0; i < lv->body_count; i++) {
        Rb4Body *b = &lv->bodies[i];
        float hw, hh, dx, dy, d;
        if (b->kind != RB4_BODY_DOOR || b->state) continue;
        if (b->flag & 4) continue;
        body_half(b, &hw, &hh);
        dx = fabsf(g->px - b->x) - hw; if (dx < 0.0f) dx = 0.0f;
        dy = fabsf(g->py - b->y) - hh; if (dy < 0.0f) dy = 0.0f;
        d = dx * dx + dy * dy;
        if (dx > r + 26.0f) continue;
        /* v110: barra de saida m5 (165x22) abre encostando/
         * andando por baixo com a chave; antes exigia o
         * centro do jogador a <=36px do centro da barra.
         * Portas internas (empilhadas da 73) nao mudam. */
        if ((b->is_exit || (b->flag & 2)) &&
            (g->py - b->y) * g->gravity_dir > 0.0f) {
            if ((g->py - b->y) * g->gravity_dir >
                hh + r * 2.0f + 60.0f)
                continue;
        } else if (hw > hh) {
            /* v112: barra interna girada (horizontal) abre
             * encostando por baixo/cima/lado, como a saida
             * da v110; o filtro de centro rejeitava quem
             * subia a escada sob a barra (68 travava).
             * Empilhadas da 73: vale a mais proxima (d). */
            if (dy > r + 6.0f) continue;
        } else {
            if (dy > r + 6.0f) continue;
            /* v125: sem filtro de centro na vertical: encostado
             * em pe pela direita, |px-b->x|=46 e |py-b->y|~54,
             * o filtro de 34px nunca abria (64/65 pareciam
             * softlock com a chave na mao). O d retangular +
             * door_blocked_by_terrain protegem; empilhadas da
             * 73 sao horizontais, ramo acima intacto. */
            if (fabsf(g->py - b->y) > hh + 6.0f) continue;
        }
        cand[ncand] = i; cand_d[ncand] = d; ncand++;
    }
    /* ordena candidatas por distancia (poucas; insertion) */
    for (i = 1; i < ncand; i++) {
        int ci = cand[i]; float cd = cand_d[i]; int j = i - 1;
        while (j >= 0 && cand_d[j] > cd) {
            cand[j + 1] = cand[j]; cand_d[j + 1] = cand_d[j]; j--;
        }
        cand[j + 1] = ci; cand_d[j + 1] = cd;
    }
    for (i = 0; i < ncand; i++) {
        Rb4Body *b = &lv->bodies[cand[i]];
        if (b->state) break; /* ja abriu uma nesta chamada */
        if (door_blocked_by_terrain(g, b->x, b->y)) continue;
        if (b->is_exit || (b->flag & 2)) {
            /* Saida: 1 dourada (fase 70 tem check=2 na saida,
             * anomalia do XML; dourada continua abrindo). */
            if (g->keys_gold >= 1) {
                g->keys_gold--;
                if (g->keys_by_id[10] > 0) g->keys_by_id[10]--;
                if (g->keys_have > 0) g->keys_have--;
                b->state = 1;
                g->door_open_at = g->level_t;
                g->door_open_x = g->px; g->door_open_y = g->py;
                g->audio_events |= RB4_SFX_DOOR_END;
                break; /* v128: 1 porta por vez */
            }
        } else {
            /* v75: check e o ID/cor da chave, nao quantidade:
             * 1 chave por porta. check=2 so a verde; check=1
             * qualquer comum (fases 64/73 tem chave verde e
             * duas portas check=1 nos dados originais). */
            int check = b->check > 0 ? b->check : 1;
            int use = -1;
            if (check == 2 && g->keys_by_id[2] > 0) use = 2;
            else if (check == 1 && g->keys_by_id[1] > 0) use = 1;
            else if (check == 1 && g->keys_by_id[2] > 0) {
                /* v82: verde so gasta em porta check=1 se nao
                 * houver porta check=2 fechada precisando dela
                 * (fases 65/67/68 travavam: gasto automatico na
                 * check1 = softlock). Nas 64/73 nao ha check2,
                 * entao o gasto necessario continua. */
                int j, check2_fechadas = 0;
                for (j = 0; j < lv->body_count; j++) {
                    Rb4Body *o = &lv->bodies[j];
                    if (o->kind == RB4_BODY_DOOR && !o->state &&
                        !(o->flag & 4) && !o->is_exit &&
                        !(o->flag & 2) && o->check == 2)
                        check2_fechadas++;
                }
                if (g->keys_by_id[2] > check2_fechadas) use = 2;
            }
            else if (check > 2 && check < 16 &&
                     g->keys_by_id[check] > 0) use = check;
            if (use > 0) {
                g->keys_by_id[use]--;
                if (g->keys_regular > 0) g->keys_regular--;
                if (g->keys_have > 0) g->keys_have--;
                b->state = 1;
                g->door_open_at = g->level_t;
                g->door_open_x = g->px; g->door_open_y = g->py;
                g->audio_events |= RB4_SFX_DOOR;
                break; /* v128: 1 porta por vez */
            }
        }
    }
}

/* ---- geometria de corpos (multi-poligono v73) ---- */
static void body_anchor_world(const Rb4Body *b, float lx, float ly,
                              float *x, float *y)
{
    float r = b->angle * (float)M_PI / 180.0f;
    float c = cosf(r), s = sinf(r);
    *x = b->x + lx * c - ly * s;
    *y = b->y + lx * s + ly * c;
}

/* Poligonos de colisao: np>1 usa bodyPolys; senao o maior (verts). */
static int body_poly_total(Rb4Game *g, const Rb4Body *b)
{
    int i, n = 0, idx = (int)(b - g->level.bodies);
    if (!v73_schema(g) || b->np <= 1) return b->vert_count >= 3 ? 1 : 0;
    for (i = 0; i < g->level.body_poly_count; i++)
        if (g->level.body_polys[i].body == idx) n++;
    return n > 0 ? n : (b->vert_count >= 3 ? 1 : 0);
}
static const float (*body_poly_verts(Rb4Game *g, const Rb4Body *b,
                                     int pi, int *nv))[2]
{
    int i, n = 0, idx = (int)(b - g->level.bodies);
    if (v73_schema(g) && b->np > 1) {
        for (i = 0; i < g->level.body_poly_count; i++) {
            if (g->level.body_polys[i].body != idx) continue;
            if (n == pi) {
                *nv = g->level.body_polys[i].nv;
                return g->level.body_polys[i].v;
            }
            n++;
        }
    }
    *nv = b->vert_count;
    return b->verts;
}
static void poly_world_vert(const Rb4Body *b, const float v[][2], int i,
                            float *x, float *y)
{
    /* v139: cache do ultimo angulo (plats 53/54 chamavam
     * cosf+sinf por vertice, 4 subpassos, mesmo angulo).
     * Chave e o float exato: resultado identico. */
    static float cache_angle = 1e30f, cache_c = 1.0f, cache_s = 0.0f;
    float c, s;
    if (b->angle != cache_angle) {
        float r = b->angle * (float)M_PI / 180.0f;
        cache_c = cosf(r); cache_s = sinf(r);
        cache_angle = b->angle;
    }
    c = cache_c; s = cache_s;
    *x = b->x + v[i][0] * c - v[i][1] * s;
    *y = b->y + v[i][0] * s + v[i][1] * c;
}

static void body_half_g(Rb4Game *g, const Rb4Body *b, float *hw, float *hh)
{
    float mx = 0.0f, my = 0.0f;
    int pi, np = g ? body_poly_total(g, b) : 0;
    if (b->radius > 0.0f) { *hw = *hh = b->radius; return; }
    if (np == 0) {
        if (b->vert_count == 0) { *hw = b->w * 0.5f; *hh = b->h * 0.5f; return; }
        np = 1;
    }
    for (pi = 0; pi < np; pi++) {
        int nv, i;
        const float (*v)[2] = g ? body_poly_verts(g, b, pi, &nv)
                                : (nv = b->vert_count, b->verts);
        for (i = 0; i < nv; i++) {
            float x, y;
            poly_world_vert(b, v, i, &x, &y);
            if (fabsf(x - b->x) > mx) mx = fabsf(x - b->x);
            if (fabsf(y - b->y) > my) my = fabsf(y - b->y);
        }
    }
    *hw = mx; *hh = my;
}
static void body_half(const Rb4Body *b, float *hw, float *hh)
{
    body_half_g(NULL, b, hw, hh);
}

static int point_in_poly_world(const Rb4Body *b, const float v[][2],
                               int nv, float px, float py)
{
    int i, inside = 0;
    if (nv < 3) return 0;
    for (i = 0; i < nv; i++) {
        float x1, y1, x2, y2;
        poly_world_vert(b, v, i, &x1, &y1);
        poly_world_vert(b, v, (i + 1) % nv, &x2, &y2);
        if ((y1 > py) != (y2 > py) &&
            px < (x2 - x1) * (py - y1) / (y2 - y1) + x1)
            inside = !inside;
    }
    return inside;
}
static int point_in_body_g(Rb4Game *g, const Rb4Body *b,
                           float px, float py)
{
    int pi, np;
    if (b->radius > 0.0f) {
        float dx = px - b->x, dy = py - b->y;
        return dx * dx + dy * dy < b->radius * b->radius;
    }
    np = body_poly_total(g, b);
    for (pi = 0; pi < np; pi++) {
        int nv;
        const float (*v)[2] = body_poly_verts(g, b, pi, &nv);
        if (point_in_poly_world(b, v, nv, px, py)) return 1;
    }
    return 0;
}
static int body_movable(const Rb4Body *b)
{
    return b->dynamic == 2 || b->kind == RB4_BODY_BUTTON ||
           b->kind == RB4_BODY_DOOR || b->kind == RB4_BODY_HAMMER ||
           (b->flag & 8) != 0;
}

static float body_weight(const Rb4Body *b)
{
    if (!b || b->dynamic != 2) return 0.0f;
    /* v82: roda/engrenagem sensor com motor e pivo cinematico
     * (so gira, nao integra): junta nao pode arrastar o centro
     * dela (gear1/2 da fase 5 caiam e levavam o motorPlane). */
    if (b->sensor && b->kind == RB4_BODY_WHEEL) return 0.0f;
    if (b->flag & 8) return 0.0f; /* v99: lift roteirizado cinematico (38/39/41) */
    if (strcmp(b->name, "lift") == 0) return 0.0f; /* v102 fase 6 */
    return 1.0f / (0.35f + (b->density > 0.05f ? b->density : 1.0f));
}

/* ---- v164: torque gravitacional de corpo com dobradica ----
 * Lucas v162 fase 2: "essa plataforma nao cai quando empurro
 * a viga e e impossivel passar". No XML original wood1 e
 * dinamico (type=2) com revolute p/ land2 na ponta direita
 * e apoiado no poste dinamico wood2; empurrar o poste o
 * derruba e a viga gira na dobradica ate virar rampa. O
 * motor nao tinha torque nenhum: gravidade so linear no
 * centro (que na wood1 e a propria ancora, centroide dos
 * verts a -135 px dela), empurrao do jogador so somava vx
 * (poste alto deslizava em pe ate a parede e travava) e
 * contato corpo-corpo so ejetava vertices. Resultado: viga
 * nunca caia. Correcao generica da classe:
 * 1) corpo dinamico kind0 com revolute p/ mundo/estatico,
 *    sem motor/engrenagem/corda, centroide longe da ancora
 *    ganha torque da gravidade em torno da ancora;
 * 2) contato de repouso: se o passo angular aumenta a
 *    penetracao em outro corpo/terreno, o angulo volta e a
 *    velocidade angular zera (viga apoiada no poste nao
 *    atravessa; sem o poste, cai ate o chao e para);
 * 3) corpo alto livre apoiado, empurrado pelo jogador,
 *    tomba (momento em torno da base) em vez de so deslizar,
 *    e a gravidade completa o tombo apos o angulo de
 *    equilibrio. Mecanismos roteirizados (motor, flag 8/16,
 *    martelo com mola, cargo/rodas/engrenagens, corda/polia)
 *    ficam fora, como ja estavam. */
static void body_centroid(const Rb4Body *b, float *cx, float *cy)
{
    int i;
    *cx = 0.0f; *cy = 0.0f;
    if (b->vert_count < 3) return;
    for (i = 0; i < b->vert_count; i++) {
        *cx += b->verts[i][0];
        *cy += b->verts[i][1];
    }
    *cx /= (float)b->vert_count;
    *cy /= (float)b->vert_count;
}
static void body_local_half(const Rb4Body *b, float *hw, float *hh)
{
    int i;
    *hw = 0.0f; *hh = 0.0f;
    for (i = 0; i < b->vert_count; i++) {
        if (fabsf(b->verts[i][0]) > *hw) *hw = fabsf(b->verts[i][0]);
        if (fabsf(b->verts[i][1]) > *hh) *hh = fabsf(b->verts[i][1]);
    }
    if (b->vert_count < 3) { *hw = b->w * 0.5f; *hh = b->h * 0.5f; }
}
static int body_has_joint(Rb4Game *g, int idx)
{
    int j;
    for (j = 0; j < g->level.joint_count; j++)
        if (g->level.joints[j].a == idx ||
            g->level.joints[j].b == idx) return 1;
    return 0;
}
static int bodies_linked(Rb4Game *g, int a, int b)
{
    int j;
    for (j = 0; j < g->level.joint_count; j++)
        if ((g->level.joints[j].a == a &&
             g->level.joints[j].b == b) ||
            (g->level.joints[j].a == b &&
             g->level.joints[j].b == a)) return 1;
    return 0;
}
static int crate_wheel_count(Rb4Game *g, int idx)
{
    int j, n = 0;
    for (j = 0; j < g->level.body_count; j++)
        if (g->level.bodies[j].kind == RB4_BODY_WHEEL &&
            bodies_linked(g, idx, j)) n++;
    return n;
}
static int free_bridge_plank(Rb4Game *g, int idx, const Rb4Body *b)
{
    return b->dynamic == 2 && b->kind == 0 && !b->sensor &&
           b->radius <= 0.0f && b->w >= 300.0f && b->h <= 32.0f &&
           !body_has_joint(g, idx);
}
/* v193: disco do cabo = cross revolute p/ bridge prismatica
 * no mundo (unico par cross+bridge do jogo, fase 13; cross da
 * 9 e manivela com gear, bridge 7/11 sao corda). */
static int cable_disc_body(Rb4Game *g, Rb4Body *b)
{
    int i, bi = (int)(b - g->level.bodies);
    if (b->dynamic != 2 || b->kind != 0) return 0;
    if (strcmp(b->name, "cross") != 0 &&
        strcmp(b->name, "bridge") != 0) return 0;
    for (i = 0; i < g->level.body_count; i++) {
        Rb4Body *o = &g->level.bodies[i];
        Rb4Joint *pj;
        if (i == bi || !bodies_linked(g, bi, i)) continue;
        if (strcmp(b->name, "cross") == 0 &&
            strcmp(o->name, "bridge") != 0) continue;
        if (strcmp(b->name, "bridge") == 0 &&
            strcmp(o->name, "cross") != 0) continue;
        pj = body_joint(g, strcmp(b->name, "bridge") == 0
                            ? bi : i, RB4_JOINT_PRISMATIC);
        if (pj && !pj->has_motor) return 1;
    }
    return 0;
}
/* v193 (fase 8, regressao v192): martelo kind7 sem flag16
 * caia sozinho no idle (0 -> -85 graus em 17,7 s) porque a
 * v192 tirou a mola e pos torque gravitacional sem trava.
 * Armado ate a alavanca wood1/wood2 passar do limiar ou o
 * jogador encostar empurrando; depois cai por gravidade e
 * fica caido (comportamento v192 ao empurrar preservado).
 * state=1 = disparado; respawn rearma (v71_reset). */
static Rb4Body *lever_hammer_body(Rb4Game *g)
{
    int i;
    for (i = 0; i < g->level.body_count; i++) {
        Rb4Body *b = &g->level.bodies[i];
        if (b->kind == RB4_BODY_HAMMER && !(b->flag & 16))
            return b;
    }
    return NULL;
}
static int lever_hammer_triggered(Rb4Game *g)
{
    /* v247 desempenho: indices do martelo/wood2 cacheados
     * por fase (era varrer todos os corpos com strcmp a
     * cada chamada, varias por subpasso). Cache validado
     * por kind/nome a cada uso; mecanica identica. */
    static int cache_level = -1, cache_count = -1;
    static int cache_hammer = -2, cache_wood2 = -2;
    Rb4Body *h;
    int i;
    if (cache_level != g->loaded_level ||
        cache_count != g->level.body_count ||
        (cache_hammer >= 0 &&
         (g->level.bodies[cache_hammer].kind != RB4_BODY_HAMMER ||
          (g->level.bodies[cache_hammer].flag & 16))) ||
        (cache_wood2 >= 0 &&
         strcmp(g->level.bodies[cache_wood2].name, "wood2") != 0)) {
        cache_level = g->loaded_level;
        cache_count = g->level.body_count;
        cache_hammer = -1;
        cache_wood2 = -1;
        for (i = 0; i < g->level.body_count; i++) {
            Rb4Body *b = &g->level.bodies[i];
            if (cache_hammer < 0 && b->kind == RB4_BODY_HAMMER &&
                !(b->flag & 16))
                cache_hammer = i;
            if (cache_wood2 < 0 && strcmp(b->name, "wood2") == 0)
                cache_wood2 = i;
        }
    }
    h = cache_hammer >= 0 ? &g->level.bodies[cache_hammer] : NULL;
    if (!h) return 1; /* sem martelo de alavanca: nada muda */
    if (h->state) return 1;
    if (cache_wood2 >= 0) {
        Rb4Body *b = &g->level.bodies[cache_wood2];
        float dev;
        dev = b->angle - b->init_angle;
        while (dev > 180.0f) dev -= 360.0f;
        while (dev < -180.0f) dev += 360.0f;
        /* empurrar a alavanca gira p/ + (idle deriva p/ -).
         * v226 (Lucas fase 8 "nao consigo empurrar essa
         * ponte"): limiar 3 -> 0 graus; empurrao curto
         * voltava sem disparar e parecia travada. */
        if (dev > 3.0f ||
            (dev > 0.0f &&
             fabsf(g->px - b->x) < 260.0f &&
             fabsf(g->py - b->y) < 260.0f)) {
            h->state = 1; return 1;
        }
    }
    /* jogador encostado no martelo empurrando/pisando */
    if (g->input_axis != 0.0f &&
        fabsf(g->px - h->x) < h->w * 0.5f +
            g->level.player_radius + 24.0f &&
        fabsf(g->py - h->y) < h->h * 0.5f +
            g->level.player_radius + 24.0f) {
        h->state = 1;
        return 1;
    }
    return 0;
}
static int body_torque_excluded(const Rb4Body *b)
{
    return b->dynamic != 2 ||
           (b->kind != 0 &&
            !(b->kind == RB4_BODY_HAMMER && !(b->flag & 16))) ||
           b->sensor ||
           (b->flag & 8) || (b->flag & 16) || b->radius > 0.0f ||
           strncmp(b->name, "cargo", 5) == 0 ||
           strncmp(b->name, "wheel", 5) == 0 ||
           strncmp(b->name, "gear", 4) == 0 ||
           strcmp(b->name, "lift") == 0 ||
           /* v168 (fase 10): swing e gangorra com centroide
            * acima do pivo; o torque generico o assentava no
            * limite e a rota ficava intransponivel. O peso do
            * jogador bascula (carry), como no original. */
           strncmp(b->name, "swing", 5) == 0 ||
           strncmp(b->name, "hamPatch", 8) == 0;
}
/* Revolute p/ mundo/estatico sem motor e sem outra junta de
 * mecanismo (engrenagem/corda/polia/prismatica/solda). Devolve
 * a ancora local no corpo. */
static int body_hinge_anchor(Rb4Game *g, int idx,
                             float *alx, float *aly)
{
    int j, found = 0;
    for (j = 0; j < g->level.joint_count; j++) {
        Rb4Joint *jt = &g->level.joints[j];
        int other;
        if (jt->a != idx && jt->b != idx) continue;
        if (jt->type != RB4_JOINT_REVOLUTE) return 0;
        if (jt->has_motor) return 0;
        other = jt->a == idx ? jt->b : jt->a;
        if (other >= 0 && other < g->level.body_count &&
            g->level.bodies[other].dynamic == 2)
            continue; /* elo p/ corpo dinamico: nao e dobradica fixa */
        if (jt->a == idx) { *alx = jt->anchor_ax; *aly = jt->anchor_ay; }
        else { *alx = jt->anchor_bx; *aly = jt->anchor_by; }
        found = 1;
    }
    return found;
}
/* v192 (manivela fase 9): ancora revolute ignorando a junta
 * gear (body_hinge_anchor retorna 0 p/ qualquer nao-revolute,
 * excluindo a cruz do torque de empurrao). So p/ empurrao. */
static int body_has_gear(Rb4Game *g, int idx)
{
    int j;
    for (j = 0; j < g->level.joint_count; j++) {
        Rb4Joint *jt = &g->level.joints[j];
        if (jt->type != RB4_JOINT_GEAR) continue;
        /* gear liga j1/j2 (revolutes), nao corpos direto */
        {
            int k, ids[2];
            ids[0] = jt->j1; ids[1] = jt->j2;
            for (k = 0; k < 2; k++) {
                Rb4Joint *rj;
                if (ids[k] < 0 || ids[k] >= g->level.joint_count)
                    continue;
                rj = &g->level.joints[ids[k]];
                if (rj->a == idx || rj->b == idx) return 1;
            }
        }
    }
    return 0;
}
static int body_revolute_anchor_any(Rb4Game *g, int idx,
                                    float *alx, float *aly)
{
    int j, found = 0;
    for (j = 0; j < g->level.joint_count; j++) {
        Rb4Joint *jt = &g->level.joints[j];
        int other;
        if (jt->a != idx && jt->b != idx) continue;
        if (jt->type != RB4_JOINT_REVOLUTE) continue;
        if (jt->has_motor) continue;
        other = jt->a == idx ? jt->b : jt->a;
        if (other >= 0 && other < g->level.body_count &&
            g->level.bodies[other].dynamic == 2)
            continue;
        if (jt->a == idx) { *alx = jt->anchor_ax; *aly = jt->anchor_ay; }
        else { *alx = jt->anchor_bx; *aly = jt->anchor_by; }
        found = 1;
    }
    return found;
}
static int body_gravity_torque(Rb4Game *g, int idx, const Rb4Body *b,
                               float *alx, float *aly,
                               float *clx, float *cly)
{
    float dx, dy;
    if (body_torque_excluded(b)) return 0;
    if (!body_hinge_anchor(g, idx, alx, aly)) return 0;
    body_centroid(b, clx, cly);
    dx = *clx - *alx; dy = *cly - *aly;
    return dx * dx + dy * dy > 24.0f * 24.0f;
}
/* v183 (Lucas fase 2: moeda sob a viga "pesada" e
 * "o jogador deve conseguir empurrar a ponte/viga
 * quando for pegar a moeda, se nao ele ficara preso"):
 * jogador no chao embaixo da viga com dobradica
 * empurrando levanta a ponta livre -- empurrando p/
 * a ponta (sair do bolso, v165) ou p/ a dobradica
 * (cunhar por baixo p/ entrar e pegar a estrela).
 * Devolve o sinal da velocidade angular que levanta a
 * ponta, ou 0 se o jogador nao esta em posicao de
 * empurrar a viga (em cima da rampa nao levanta:
 * subir a rampa continua igual). */
static int hinge_lift_dir(Rb4Game *g, int idx, Rb4Body *b)
{
    float alx, aly, clx, cly, axw, ayw, fx, fy;
    float dx, dy, rx, ry, len2, proj, cross;
    int para_ponta, para_dobradica, embaixo;
    /* v239: na viga da fase 2 a geometria roda mesmo sem
     * input/no ar p/ travar o levantamento ao sair da
     * estrutura caida (ver abaixo); nas outras, retorno
     * rapido como antes. */
    if ((g->input_axis == 0.0f || !g->grounded) &&
        !(g->level.id == 2 && strcmp(b->name, "wood1") == 0))
        return 0;
    if (!body_gravity_torque(g, idx, b, &alx, &aly,
                             &clx, &cly)) return 0;
    if ((g->py - b->y) * g->gravity_dir <= 0.0f) return 0;
    body_anchor_world(b, alx, aly, &axw, &ayw);
    /* ponta livre ~ ancora + 2*(centroide-ancora) */
    body_anchor_world(b, 2.0f * clx - alx,
                      2.0f * cly - aly, &fx, &fy);
    dx = fx - axw; dy = fy - ayw;
    rx = g->px - axw; ry = g->py - ayw;
    len2 = dx * dx + dy * dy;
    if (len2 < 1.0f) return 0;
    proj = (rx * dx + ry * dy) / len2;
    cross = dx * ry - dy * rx;
    /* embaixo do segmento ancora->ponta (sinal do
     * produto vetorial normalizado pelo lado da ponta) */
    embaixo = cross * dx * g->gravity_dir > 0.0f;
    /* v184 (Lucas: "a viga sobe pelo lado de fora, ela
     * deve subir so quando empurrar por dentro"): a
     * v183 aceitava proj > 0.95 mesmo fora/antes da
     * ponta, e a viga comecava a subir com o jogador
     * ainda ~100 px longe dela. Agora so levanta por
     * DENTRO: jogador sob o segmento ancora->ponta
     * (bolso, proj entre 0 e 1 e embaixo), ou encostado
     * de verdade na ponta/face de baixo cunhando
     * devagar (distancia ao segmento <= raio + meia
     * espessura + folga). Longe da viga, nada sobe. */
    {
        float len = sqrtf(len2);
        float pc = proj < 0.0f ? 0.0f : proj > 1.0f ? 1.0f : proj;
        float qx = axw + dx * pc, qy = ayw + dy * pc;
        float ddx = g->px - qx, ddy = g->py - qy;
        float dist = sqrtf(ddx * ddx + ddy * ddy);
        float meia = (b->w < b->h ? b->w : b->h) * 0.5f;
        /* v185 (Lucas, video do original: "de novo a
         * plataforma subiu por fora"): SEM excecao de
         * ponta/encostado. So levanta com o centro do
         * jogador SOB o segmento ancora->ponta (dentro
         * do bolso, proj 0..1 e embaixo). Aproximando
         * pelo lado de fora da ponta, encostando nela ou
         * empurrando devagar de fora, a viga NAO sobe --
         * no original o jogador entra por baixo antes da
         * queda, pega a moeda e levanta empurrando por
         * dentro p/ sair. */
        int dentro = embaixo && proj >= 0.0f && proj <= 1.0f;
        /* v239 (Lucas fase 2: "ainda esta sendo levantada
         * por fora, ela deve ser levantada apenas quando
         * o jogador estiver dentro da estrutura; se ele
         * empurrar a estrutura e sair ele nao podera mais
         * levantar ela, apenas se reiniciar a fase"):
         * SEM cunha por fora (a v236-v238 levantava
         * encostado na ponta caida -- removida). Na fase 2
         * so levanta de DENTRO do bolso (embaixo do
         * segmento ancora->ponta). Viga caida (>20 graus)
         * com o jogador fora trava o levantamento pelo
         * resto da tentativa, mesmo se ele voltar p/
         * dentro; so reiniciar a fase (ou respawn, que
         * restaura os corpos) rearma, no v71_reset.
         * Empurrando forte por fora continua subindo a
         * rampa, sem levantar a viga. */
        if (g->level.id == 2 && strcmp(b->name, "wood1") == 0) {
            /* "fora da estrutura" p/ travar e o bolso no
             * chao entre a ponta e a dobradica, nao o
             * teste fino do segmento: entrando por baixo
             * com a viga caindo, o centro passa um instante
             * fora do segmento (rota gravada da fase 2) e
             * travar ali prendia o jogador dentro sem
             * levantar p/ sair. No chao e claramente fora
             * do bolso (a esquerda da ponta, a direita da
             * dobradica ou em cima da rampa), trava. Pulo
             * dentro do bolso nao trava. */
            int no_bolso = g->px >= fx - 40.0f &&
                           g->px <= axw + 40.0f &&
                           g->py > 380.0f;
            if (!no_bolso && g->grounded &&
                fabsf(b->angle - b->init_angle) > 20.0f)
                g->beam2_lift_locked = 1;
            if (g->beam2_lift_locked) dentro = 0;
            /* v240 (Lucas foto 2026-12-27 17:57: viga
             * levantada sozinha no ar, colisao errada c/
             * o jogador): dentro do bolso nao basta --
             * encostado na parede da dobradica empurrando
             * p/ direita, a bolinha esta ~90 px abaixo da
             * viga e ela ficava segurada a -24 graus no
             * ar sem contato nenhum. Levantar exige
             * contato real c/ a face de baixo (distancia
             * ao segmento <= raio + meia espessura +
             * folga curta); sem contato a viga cai e
             * assenta, e a colisao c/ o jogador volta a
             * ser a normal (a face de baixo so e ignorada
             * p/ nao ejetar quem esta empurrando ela). */
            if (dist > g->level.player_radius + meia + 8.0f)
                dentro = 0;
        }
        /* fora da fase 2, contato real na ponta continua
         * levantando (pranchas); na fase 2, so por dentro */
        if (g->level.id != 2 && embaixo && proj >= 0.92f &&
            proj <= 1.10f &&
            dist <= g->level.player_radius + meia + 10.0f)
            dentro = 1;
        (void)len;
        /* empurrando no sentido ancora->ponta (sair do
         * bolso): so de dentro do bolso */
        para_ponta = dx * g->input_axis > 0.0f && dentro &&
                     g->grounded;
        /* Cunha por baixo so empurrando devagar (analogico
         * ate ~2/3): empurrando forte pelo pe da rampa o
         * jogador sobe a rampa como antes (degrau v176);
         * devagar e encostado na ponta/embaixo ele levanta
         * a viga e entra atras da estrela. Ja dentro,
         * empurrar devagar mantem a viga levantada. */
        /* v186 (Lucas: "a viga saiu voando e nao esta
         * caindo"): entrar por baixo empurrando p/ a
         * dobradica NAO levanta a viga em queda -- ela
         * cai e assenta como rampa atras/acima do
         * jogador, como no original. O retorno 2x marca
         * "entrando por dentro" (colisao da face de
         * baixo nao ejeta o jogador p/ cima da rampa);
         * levantamento de verdade (1x) e sair p/ a
         * ponta, ou cunhar devagar sob a viga ja caida. */
        para_dobradica = (axw - g->px) * g->input_axis > 0.0f &&
                         dentro && g->grounded;
    }
    if (!para_ponta && !para_dobradica) return 0;
    return (dx < 0.0f ? 1 : -1) * (g->gravity_dir > 0.0f
                                   ? 1 : -1) *
           (para_ponta ? 1 : 2);
}

/* v166 (Lucas preso na fase 2): corpo alto livre ja caido
 * e assentado (poste deitado) nao trava a dobradica: a
 * ponta dele atravessada na viga anulava o levantamento
 * pelo clamp de repouso. Em pe (apoio) conta normal. */
static int body_is_fallen_tall_free(Rb4Game *g, int idx,
                                    Rb4Body *b)
{
    float hw, hh, dev;
    if (b->dynamic != 2 || body_has_joint(g, idx)) return 0;
    body_local_half(b, &hw, &hh);
    if (!(hh > hw * 1.5f && hh > 20.0f)) return 0;
    dev = fabsf(b->angle - b->init_angle);
    while (dev > 180.0f) dev -= 360.0f;
    return fabsf(dev) >= 45.0f;
}
/* Penetração maxima (px) do poligono do corpo em outros
 * corpos e abaixo da superficie do terreno, amostrando as
 * arestas. So p/ candidatos a torque (poucos por fase). */
static float body_penetration(Rb4Game *g, int idx, Rb4Body *b)
{
    Rb4Level *lv = &g->level;
    float worst = 0.0f;
    float alx = 0.0f, aly = 0.0f, anchor_x, anchor_y;
    int pi, np = body_poly_total(g, b);
    /* v205: broadphase local exato -- skip/half de cada outro
     * corpo nao mudam durante esta chamada (so `worst` muda),
     * mas eram recalculados por ponto amostrado (fase 13:
     * ~51M body_half_g em 15,6k passos). Valores identicos,
     * so hoist p/ 1x por corpo. */
    float o_hw[RB4_MAX_BODIES], o_hh[RB4_MAX_BODIES];
    int o_skip[RB4_MAX_BODIES], oi0;
    for (oi0 = 0; oi0 < lv->body_count && oi0 < RB4_MAX_BODIES;
         oi0++) {
        Rb4Body *o = &lv->bodies[oi0];
        o_skip[oi0] = oi0 == idx || o->sensor ||
            bodies_linked(g, idx, oi0) ||
            body_is_fallen_tall_free(g, oi0, o) ||
            strncmp(o->name, "hamPatch", 8) == 0 ||
            !filter_collide(g, b->cat, b->mask, o->cat, o->mask);
        if (!o_skip[oi0]) body_half_g(g, o, &o_hw[oi0], &o_hh[oi0]);
    }
    body_hinge_anchor(g, idx, &alx, &aly);
    body_anchor_world(b, alx, aly, &anchor_x, &anchor_y);
    for (pi = 0; pi < np; pi++) {
        int nv, i;
        const float (*v)[2] = body_poly_verts(g, b, pi, &nv);
        for (i = 0; i < nv; i++) {
            float x1, y1, x2, y2, ex, ey, elen;
            int n, k;
            poly_world_vert(b, v, i, &x1, &y1);
            poly_world_vert(b, v, (i + 1) % nv, &x2, &y2);
            ex = x2 - x1; ey = y2 - y1;
            elen = sqrtf(ex * ex + ey * ey);
            n = (int)(elen / 12.0f) + 1;
            if (n > 40) n = 40;
            for (k = 0; k <= n; k++) {
                float px = x1 + ex * (float)k / (float)n;
                float py = y1 + ey * (float)k / (float)n;
                int oi, sj;
                for (oi = 0; oi < lv->body_count; oi++) {
                    Rb4Body *o = &lv->bodies[oi];
                    if (o_skip[oi]) continue; /* v205 hoist */
                    if (fabsf(px - o->x) > o_hw[oi] + 2.0f ||
                        fabsf(py - o->y) > o_hh[oi] + 2.0f) continue;
                    if (!point_in_body_g(g, o, px, py)) continue;
                    /* profundidade: distancia a aresta mais perto */
                    {
                        int opi, onp = body_poly_total(g, o);
                        float best = 1e18f;
                        for (opi = 0; opi < onp; opi++) {
                            int onv, m;
                            const float (*ov)[2] =
                                body_poly_verts(g, o, opi, &onv);
                            for (m = 0; m < onv; m++) {
                                float ax, ay, bx, by, cx, cy, dx, dy, d2;
                                Rb4Segment s;
                                poly_world_vert(o, ov, m, &ax, &ay);
                                poly_world_vert(o, ov, (m + 1) % onv,
                                                &bx, &by);
                                memset(&s, 0, sizeof(s));
                                s.x1 = ax; s.y1 = ay;
                                s.x2 = bx; s.y2 = by;
                                closest_on_segment(px, py, &s, &cx, &cy);
                                dx = px - cx; dy = py - cy;
                                d2 = dx * dx + dy * dy;
                                if (d2 < best) best = d2;
                            }
                        }
                        if (best < 1e17f && sqrtf(best) > worst)
                            worst = sqrtf(best);
                    }
                }
                /* abaixo da superficie do terreno (gravidade
                 * normal; invertida usa o teto). Perto da
                 * ancora nao conta: a ponta da dobradica nasce
                 * embutida no penhasco/parede por desenho. */
                if ((px - anchor_x) * (px - anchor_x) +
                    (py - anchor_y) * (py - anchor_y) < 40.0f * 40.0f)
                    continue;
                for (sj = 0; sj < lv->segment_count; sj++) {
                    const Rb4Segment *s = &lv->segments[sj];
                    float lo = s->x1 < s->x2 ? s->x1 : s->x2;
                    float hi = s->x1 < s->x2 ? s->x2 : s->x1;
                    float sy, depth;
                    if (hi - lo < 18.0f || px < lo || px > hi) continue;
                    if (fabsf(s->y2 - s->y1) > (hi - lo) * 0.9f) continue;
                    if (!filter_collide(g, b->cat, b->mask,
                                        s->cat, s->mask)) continue;
                    /* v192 (viga fase 8): pivo embutido >20px
                     * abaixo da superficie deste segmento: o
                     * corpo nasce dentro do penhasco por
                     * desenho, nao e apoio de repouso */
                    if (anchor_x >= lo && anchor_x <= hi) {
                        float asy = s->y1 + (s->y2 - s->y1) *
                            ((anchor_x - s->x1) / (s->x2 - s->x1));
                        if ((anchor_y - asy) * g->gravity_dir >
                            20.0f) continue;
                    }
                    sy = s->y1 + (s->y2 - s->y1) *
                         ((px - s->x1) / (s->x2 - s->x1));
                    depth = (py - sy) * g->gravity_dir;
                    if (depth > 0.0f && depth < 40.0f && depth > worst)
                        worst = depth;
                }
            }
        }
    }
    /* Sentido inverso: canto do suporte dentro do corpo com
     * dobradica (poste fino sob a viga: os pontos amostrados
     * da viga dentro do poste ficam perto da aresta lateral
     * dele e a profundidade saia ~0; o canto superior do
     * poste dentro da viga mede a penetracao de verdade). */
    {
        int oi;
        float bhw, bhh;
        body_half_g(g, b, &bhw, &bhh);
        for (oi = 0; oi < lv->body_count; oi++) {
            Rb4Body *o = &lv->bodies[oi];
            int opi, onp;
            if (o_skip[oi]) continue; /* v205 hoist */
            if (fabsf(o->x - b->x) > bhw + o_hw[oi] + 8.0f ||
                fabsf(o->y - b->y) > bhh + o_hh[oi] + 8.0f) continue;
            onp = body_poly_total(g, o);
            for (opi = 0; opi < onp; opi++) {
                int onv, m;
                const float (*ov)[2] = body_poly_verts(g, o, opi, &onv);
                for (m = 0; m < onv; m++) {
                    float x1, y1, x2, y2, ex, ey, elen;
                    int n, k;
                    poly_world_vert(o, ov, m, &x1, &y1);
                    poly_world_vert(o, ov, (m + 1) % onv, &x2, &y2);
                    ex = x2 - x1; ey = y2 - y1;
                    elen = sqrtf(ex * ex + ey * ey);
                    n = (int)(elen / 12.0f) + 1;
                    if (n > 40) n = 40;
                    for (k = 0; k <= n; k++) {
                        float px = x1 + ex * (float)k / (float)n;
                        float py = y1 + ey * (float)k / (float)n;
                        float best = 1e18f;
                        int pj;
                        if (!point_in_body_g(g, b, px, py)) continue;
                        for (pj = 0; pj < np; pj++) {
                            int nv2, q;
                            const float (*v2)[2] =
                                body_poly_verts(g, b, pj, &nv2);
                            for (q = 0; q < nv2; q++) {
                                float ax, ay, bx, by, cx, cy, dx, dy, d2;
                                Rb4Segment s;
                                poly_world_vert(b, v2, q, &ax, &ay);
                                poly_world_vert(b, v2, (q + 1) % nv2,
                                                &bx, &by);
                                memset(&s, 0, sizeof(s));
                                s.x1 = ax; s.y1 = ay;
                                s.x2 = bx; s.y2 = by;
                                closest_on_segment(px, py, &s, &cx, &cy);
                                dx = px - cx; dy = py - cy;
                                d2 = dx * dx + dy * dy;
                                if (d2 < best) best = d2;
                            }
                        }
                        if (best < 1e17f && sqrtf(best) > worst)
                            worst = sqrtf(best);
                    }
                }
            }
        }
    }
    return worst;
}

/* ---- ativacao: Button m2 / Presser m3 / auto ---- */
static Rb4Body *find_button(Rb4Game *g, int button_id, int system)
{
    int i;
    if (button_id <= 0) return NULL;
    for (i = 0; i < g->level.body_count; i++) {
        Rb4Body *b = &g->level.bodies[i];
        if (b->kind == RB4_BODY_BUTTON && b->button_id == button_id &&
            (system == 0 || b->system == system))
            return b;
    }
    return NULL;
}
/* Alvo de Button: ativo se botao (ou alt) esta acionado. */
static int button_target_active(Rb4Game *g, const Rb4Body *b)
{
    Rb4Body *btn;
    if (b->auto_cycle || b->system == 3) return 1;
    btn = find_button(g, b->button_id, 1);
    if (btn && btn->state) return 1;
    btn = find_button(g, b->alt_button_id, 1);
    if (btn && btn->state) return 1;
    if (b->button_id <= 0 && b->alt_button_id <= 0) return 1;
    return 0;
}
/* Alvo de Presser: nasce on_by_default; cada presser ligado
 * (latched) inverte. Sem presser, fica no padrao (auto). */
static int presser_target_on(Rb4Game *g, int on_by_default,
                             int target_kind, int target_body,
                             int target_sensor, int target_conveyor)
{
    int i, flips = 0, found = 0;
    for (i = 0; i < g->level.button_link_count; i++) {
        Rb4ButtonLink *l = &g->level.button_links[i];
        if (l->system != 2 || l->target_kind != target_kind) continue;
        if (target_kind == 3 || target_kind == 6 ||
            target_kind == 7) {
            if (l->target_body != target_body) continue;
        } else if (target_kind == 4) {
            if (l->target_sensor != target_sensor) continue;
        } else if (target_kind == 5) {
            if (l->target_conveyor != target_conveyor) continue;
        } else continue;
        found = 1;
        if (l->button_body >= 0 && l->button_body < g->level.body_count &&
            g->level.bodies[l->button_body].latched)
            flips ^= 1;
    }
    if (!found) return on_by_default;
    return on_by_default ^ flips;
}
/* v207 chefe 45 (video do Lucas, 2026-12-24): com o chefe
 * presente as prensas so se mexem quando ele pula. Fase A:
 * ele pula p/ fora pelo lado onde esta, a onda corre do
 * lado oposto ate o lado dele (ultima coluna = refugio) e
 * ele volta pelo lado oposto cansado p/ levar a pisada.
 * Fase B (chefe fora): padroes sozinhos a cada 4 s,
 * {2,3} {1,4} {0,2,4} {1,3,5} {0,1,4,5}. Fase C: ele pula
 * no canto p/ chamar a bomba e as prensas ficam no topo.
 * Perfil de cada descida: 0,48 s descendo, 0,55 s no
 * fundo, 1,25 s subindo. Retorna o y alvo da prensa, ou
 * -1e9 se nao e prensa da 45. */
static float boss45_press_profile(float t, float top, float bot)
{
    if (t < 0.0f || t >= 2.28f) return top;
    if (t < 0.48f) return top + (bot - top) * (t / 0.48f);
    if (t < 1.03f) return bot;
    return bot - (bot - top) * ((t - 1.03f) / 1.25f);
}
static float boss45_press_y(Rb4Game *g, Rb4Body *b,
                            float top, float bot)
{
    static const int padroes[5] = {
        (1 << 2) | (1 << 3), (1 << 1) | (1 << 4),
        (1 << 0) | (1 << 2) | (1 << 4),
        (1 << 1) | (1 << 3) | (1 << 5),
        (1 << 0) | (1 << 1) | (1 << 4) | (1 << 5)
    };
    Rb4Boss *boss = &g->level.boss;
    int col;
    if (g->level.id != 45 || !b->control ||
        strncmp(b->name, "hammer", 6) != 0 ||
        b->name[6] < '0' || b->name[6] > '5' || b->name[7])
        return -1e9f;
    col = b->name[6] - '0';
    if (g->boss_intro_t > 0 || boss->defeated ||
        boss->phase == 2)
        return top; /* intro segura; fase C prensas paradas */
    if (boss->phase == 0) {
        int ordem;
        if (!boss->shots_left) return top; /* ainda nao pulou */
        ordem = boss->shots_left > 0 ? col : 5 - col;
        if (ordem > 4) return top; /* refugio no lado dele */
        return boss45_press_profile(
            boss->action_t - 0.3f - ordem * 0.28f, top, bot);
    }
    if (boss->phase == 1) {
        float t = boss->state_t - 3.4f;
        int idx = (int)(t / 4.0f);
        if (t < 0.0f || idx > 4) return top;
        if (!(padroes[idx] & (1 << col))) return top;
        return boss45_press_profile(t - idx * 4.0f, top, bot);
    }
    return top;
}
static int hammer_on(Rb4Game *g, Rb4Body *b)
{
    int idx = (int)(b - g->level.bodies);
    if (b->control) return g->level.boss.phase != 2; /* v98: prensas param no ato C da 45 */
    if (b->kind == RB4_BODY_HAMMER)
        return presser_target_on(g, b->on_by_default, 3, idx, -1, -1);
    /* v99: hamPatch acompanha a prensa do mesmo button_id (40
     * nascia desligada e a coluna descia sozinha). */
    if (b->kind == 0 && (b->flag & 16)) {
        int i;
        for (i = 0; i < g->level.body_count; i++) {
            Rb4Body *h = &g->level.bodies[i];
            if (h->kind == RB4_BODY_HAMMER &&
                h->button_id == b->button_id)
                return hammer_on(g, h);
        }
    }
    return 1;
}
static int lift_on(Rb4Game *g, Rb4Body *b)
{
    int idx = (int)(b - g->level.bodies);
    return presser_target_on(g, b->on_by_default, 6, idx, -1, -1);
}
/* v162: ligacao LaserTurner (triangulo kind 10) -> lasers,
 * provada nos construtores Level_49/51/52/54/56/59 do binario
 * original. O JSON perdeu o nome do grupo (laser_1..4); a tabela
 * usa a ordem dos sensores kind 9/10 em assets-v79, conferida em
 * 2026-12-22 contra a geometria dos corpos laser_* do XML
 * (segmentos = vertices-1: 49: 7+5+1, 54: 1+4, 59: 1+1+1+4).
 * Grupo 0 = sem turner (laser sempre ligado). Se o conversor um
 * dia gravar o grupo no JSON, trocar esta tabela pelo dado. */
static int sensor_ordinal(Rb4Game *g, Rb4Sensor *s)
{
    int i, ord = 0;
    for (i = 0; i < g->level.sensor_count; i++) {
        if (&g->level.sensors[i] == s) return ord;
        if (g->level.sensors[i].kind == s->kind) ord++;
    }
    return -1;
}
static int laser_turner_group(Rb4Game *g, Rb4Sensor *s)
{
    int ord = sensor_ordinal(g, s);
    switch (g->level.id) {
    case 49: return ord < 12 ? 1 : 2; /* laser_1+laser_2 / laser_3 */
    case 51: return 1;
    case 52: return ord + 1;
    case 54: return ord == 0 ? 1 : 2; /* laser_1 / laser_2 */
    case 56: return 1;
    case 59: return ord < 3 ? 0 : 1; /* laser_1..3 livres */
    default: return 0;
    }
}
static int triangle_turner_group(Rb4Game *g, Rb4Sensor *s)
{
    int ord = sensor_ordinal(g, s);
    switch (g->level.id) {
    case 49: return ord + 1;
    case 51: return 1;
    case 52: return ord + 1;
    case 54: return s->period > 0.0f ? 1 : 2; /* 1-3 sync / 4 */
    case 56: return 1;
    case 59: return 1;
    default: return 0;
    }
}
static int sensor_on(Rb4Game *g, Rb4Sensor *s)
{
    int idx = (int)(s - g->level.sensors);
    int i;
    if (s->kind != RB4_SENSOR_LASER) return 1;
    if (!presser_target_on(g, s->on_by_default, 4, -1, idx, -1))
        return 0;
    /* v162: LaserTurner acionado desliga os lasers do grupo.
     * state = temporario (fullDelay>0), taken = permanente. */
    {
        int grp = laser_turner_group(g, s);
        if (grp > 0) {
            for (i = 0; i < g->level.sensor_count; i++) {
                Rb4Sensor *t = &g->level.sensors[i];
                if (t->kind == RB4_SENSOR_TRIANGLE &&
                    (t->state || t->taken) &&
                    triangle_turner_group(g, t) == grp)
                    return 0;
            }
        }
    }
    /* v104 fase 40: lasers do orbe seguem o presser do wheel
     * na mesma posicao (link targetKind=wheel). */
    for (i = 0; i < g->level.body_count; i++) {
        Rb4Body *b = &g->level.bodies[i];
        if (b->kind != 6) continue;
        if (fabsf(b->init_x - (s->x + s->w * 0.5f)) > 90.0f ||
            fabsf(b->init_y - (s->y + s->h * 0.5f)) > 90.0f)
            continue;
        if (!presser_target_on(g, b->on_by_default, 7, i, -1, -1))
            return 0;
    }
    return 1;
}
static int conveyor_on(Rb4Game *g, Rb4Conveyor *c)
{
    int idx = (int)(c - g->level.conveyors);
    if (!v73_schema(g)) return 1;
    return presser_target_on(g, c->on_by_default, 5, -1, -1, idx);
}

/* ---- colisao corpo x terreno / corpo x corpo ---- */
static void body_collide_terrain(Rb4Game *g, Rb4Body *b)
{
    Rb4Level *lv = &g->level;
    int j, iter, pi, np;
    if (b->sensor || b->dynamic != 2) return;
    if (v73_schema(g) && b->cat == 0) return;
    np = body_poly_total(g, b);
    for (iter = 0; iter < 2; iter++) {
        for (pi = 0; pi < np; pi++) {
            int nv, i;
            const float (*v)[2] = body_poly_verts(g, b, pi, &nv);
            for (i = 0; i < nv; i++) {
                float vx, vy;
                poly_world_vert(b, v, i, &vx, &vy);
                for (j = 0; j < lv->segment_count; j++) {
                    const Rb4Segment *s = &lv->segments[j];
                    float lo = s->x1 < s->x2 ? s->x1 : s->x2;
                    float hi = s->x1 < s->x2 ? s->x2 : s->x1;
                    float cx, cy, dx, dy, d2;
                    if (v73_schema(g) &&
                        !filter_collide(g, b->cat, b->mask,
                                        s->cat, s->mask))
                        continue;
                    if (vx < lo - 6.0f || vx > hi + 6.0f) continue;
                    if (vy < (s->y1 < s->y2 ? s->y1 : s->y2) - 44.0f ||
                        vy > (s->y1 > s->y2 ? s->y1 : s->y2) + 44.0f)
                        continue;
                    if (hi - lo > 18.0f &&
                        fabsf(s->y2 - s->y1) < (hi - lo) * 0.9f &&
                        vx >= lo && vx <= hi && b->vy >= -30.0f) {
                        float sy = s->y1 + (s->y2 - s->y1) *
                                   ((vx - s->x1) / (s->x2 - s->x1));
                        /* v75: so pousa em superficie na direcao
                         * da gravidade (plataforma acima nao
                         * ejeta o cargo p/ cima, fase 64). */
                        if (vy > sy && vy < sy + 40.0f &&
                            (sy - b->y) * g->gravity_dir > -14.0f &&
                            (!s->one_side || vy - b->vy * 0.02f <= sy + 6.0f)) {
                            b->y -= vy - sy;
                            vy = sy;
                            b->grounded = 1;
                            if (b->vy > 0.0f)
                                b->vy = b->rst > 0.05f && b->vy > 320.0f
                                            ? -b->vy * b->rst : 0.0f;
                            continue;
                        }
                    }
                    closest_on_segment(vx, vy, s, &cx, &cy);
                    dx = vx - cx; dy = vy - cy;
                    d2 = dx * dx + dy * dy;
                    if (d2 < 16.0f && d2 > 0.0001f) {
                        float d = sqrtf(d2);
                        float push = 4.0f - d;
                        float nx = dx / d, ny = dy / d;
                        if (s->one_side && ny > -0.3f) continue;
                        b->x += nx * push;
                        b->y += ny * push;
                        if (ny < -0.5f) {
                            b->grounded = 1;
                            if (b->vy > 0.0f) b->vy = 0.0f;
                        }
                        vx += nx * push; vy += ny * push;
                    }
                }
            }
        }
        if (b->radius > 0.0f) {
            for (j = 0; j < lv->segment_count; j++) {
                const Rb4Segment *s = &lv->segments[j];
                float cx, cy, dx, dy, d2, rr = b->radius;
                if (v73_schema(g) &&
                    !filter_collide(g, b->cat, b->mask, s->cat, s->mask))
                    continue;
                if (b->x < (s->x1 < s->x2 ? s->x1 : s->x2) - rr ||
                    b->x > (s->x1 > s->x2 ? s->x1 : s->x2) + rr ||
                    b->y < (s->y1 < s->y2 ? s->y1 : s->y2) - rr ||
                    b->y > (s->y1 > s->y2 ? s->y1 : s->y2) + rr)
                    continue;
                closest_on_segment(b->x, b->y, s, &cx, &cy);
                dx = b->x - cx; dy = b->y - cy;
                d2 = dx * dx + dy * dy;
                if (d2 < rr * rr && d2 > 0.0001f) {
                    float d = sqrtf(d2);
                    if (s->one_side && dy / d > -0.3f) continue;
                    b->x += dx / d * (rr - d);
                    b->y += dy / d * (rr - d);
                    {
                        float vn = b->vx * dx / d + b->vy * dy / d;
                        if (vn < 0.0f) {
                            b->vx -= vn * dx / d;
                            b->vy -= vn * dy / d;
                        }
                    }
                    if (dy / d < -0.5f) {
                        b->grounded = 1;
                        if (b->vy > 0.0f)
                            b->vy = b->rst > 0.05f && b->vy > 320.0f
                                        ? -b->vy * b->rst : 0.0f;
                    }
                }
            }
        }
    }
}

static void body_collide_bodies(Rb4Game *g, Rb4Body *b)
{
    Rb4Level *lv = &g->level;
    int i, j, k, pi, np;
    float bhw, bhh;
    if (b->sensor || b->dynamic != 2) return;
    if (v73_schema(g) && b->cat == 0) return;
    body_half_g(g, b, &bhw, &bhh);
    np = body_poly_total(g, b);
    for (i = 0; i < lv->body_count; i++) {
        Rb4Body *o = &lv->bodies[i];
        float ohw, ohh;
        int opi, onp;
        if (o == b || o->sensor) continue;
        /* v75: corpos ligados por junta nao colidem entre si
         * (collideConnected=false do Box2D original): a roda
         * dentro do cargo era ejetada p/ cima a cada subpasso
         * e o carrinho explodia. */
        {
            int bi = (int)(b - lv->bodies), oi = i, jj, linked = 0;
            for (jj = 0; jj < lv->joint_count; jj++) {
                Rb4Joint *jt = &lv->joints[jj];
                if ((jt->a == bi && jt->b == oi) ||
                    (jt->a == oi && jt->b == bi)) { linked = 1; break; }
            }
            if (linked) continue;
            /* v164/v166: corpo com dobradica nao e ejetado
             * (clamp resolve a rotacao), mas carga POR CIMA
             * dele colide: carrinho da fase 13 atravessava a
             * plane1. Poste-suporte sob a viga (kind0, centro
             * abaixo do pivo) continua sem contato. */
            {
                float a1, a2, c1, c2;
                if (body_gravity_torque(g, bi, b, &a1, &a2, &c1, &c2))
                    continue;
                if (body_gravity_torque(g, oi, o, &a1, &a2, &c1, &c2)) {
                    float axw, ayw;
                    body_anchor_world(o, a1, a2, &axw, &ayw);
                    if (!((b->kind == RB4_BODY_CRATE ||
                           b->kind == RB4_BODY_BOULDER ||
                           b->kind == RB4_BODY_WHEEL ||
                           b->radius > 0.0f) &&
                          (b->y - ayw) * g->gravity_dir <= 10.0f))
                        continue;
                }
            }
        }
        if (o->kind == RB4_BODY_DOOR && v71_door_open(g, o)) continue;
        if (!filter_collide(g, b->cat, b->mask, o->cat, o->mask))
            continue;
        body_half_g(g, o, &ohw, &ohh);
        if (fabsf(b->x - o->x) > bhw + ohw + 4.0f ||
            fabsf(b->y - o->y) > bhh + ohh + 4.0f)
            continue;
        if (b->radius > 0.0f && o->radius > 0.0f) {
            float dx = b->x - o->x, dy = b->y - o->y;
            float rr = b->radius + o->radius;
            float d2 = dx * dx + dy * dy;
            if (d2 < rr * rr && d2 > 0.01f) {
                float d = sqrtf(d2);
                b->x += dx / d * (rr - d);
                b->y += dy / d * (rr - d);
                if (dy / d < -0.5f) {
                    b->grounded = 1;
                    if (b->vy > 0.0f) b->vy = 0.0f;
                }
            }
            continue;
        }
        onp = body_poly_total(g, o);
        for (pi = 0; pi < np; pi++) {
            int nv;
            const float (*v)[2] = body_poly_verts(g, b, pi, &nv);
            for (j = 0; j < nv; j++) {
                float vx, vy, best_d2 = 1e18f, bcx = 0, bcy = 0;
                poly_world_vert(b, v, j, &vx, &vy);
                if (!point_in_body_g(g, o, vx, vy)) continue;
                for (opi = 0; opi < onp; opi++) {
                    int onv;
                    const float (*ov)[2] =
                        body_poly_verts(g, o, opi, &onv);
                    for (k = 0; k < onv; k++) {
                        float x1, y1, x2, y2, cx, cy, dx, dy, d2;
                        Rb4Segment s;
                        poly_world_vert(o, ov, k, &x1, &y1);
                        poly_world_vert(o, ov, (k + 1) % onv, &x2, &y2);
                        memset(&s, 0, sizeof(s));
                        s.x1 = x1; s.y1 = y1; s.x2 = x2; s.y2 = y2;
                        closest_on_segment(vx, vy, &s, &cx, &cy);
                        dx = vx - cx; dy = vy - cy;
                        d2 = dx * dx + dy * dy;
                        if (d2 < best_d2) {
                            best_d2 = d2; bcx = cx; bcy = cy;
                        }
                    }
                }
                if (best_d2 < 1e17f) {
                    float dx = bcx - vx, dy = bcy - vy;
                    float d = sqrtf(dx * dx + dy * dy);
                    /* v166: contra dobradica, so ejeccao p/ cima */
                    {
                        float a1, a2, c1, c2;
                        if (body_gravity_torque(g, i, o,
                                                &a1, &a2, &c1, &c2) &&
                            dy * g->gravity_dir >= -2.0f)
                            continue;
                    }
                    if (d > 0.01f) {
                        b->x += dx + dx / d * 2.0f;
                        b->y += dy + dy / d * 2.0f;
                        if (dy < -2.0f) {
                            b->grounded = 1;
                            if (b->vy > 0.0f) b->vy = 0.0f;
                        }
                    }
                }
            }
        }
        /* v166: roda/pedra/disco contra arestas do poligono
         * (antes so reagia com o centro dentro: afundava ate
         * o raio). Contra dobradica, so normal de topo. */
        if (b->radius > 0.0f && onp > 0) {
            int o_torque;
            float a1, a2, c1, c2;
            o_torque = body_gravity_torque(g, i, o, &a1, &a2, &c1, &c2);
            for (opi = 0; opi < onp; opi++) {
                int onv;
                const float (*ov)[2] = body_poly_verts(g, o, opi, &onv);
                for (k = 0; k < onv; k++) {
                    float x1, y1, x2, y2, cx, cy, dx, dy, d2, d, nx, ny;
                    Rb4Segment sg;
                    poly_world_vert(o, ov, k, &x1, &y1);
                    poly_world_vert(o, ov, (k + 1) % onv, &x2, &y2);
                    memset(&sg, 0, sizeof(sg));
                    sg.x1 = x1; sg.y1 = y1; sg.x2 = x2; sg.y2 = y2;
                    closest_on_segment(b->x, b->y, &sg, &cx, &cy);
                    dx = b->x - cx; dy = b->y - cy;
                    d2 = dx * dx + dy * dy;
                    if (d2 >= b->radius * b->radius || d2 < 0.01f)
                        continue;
                    d = sqrtf(d2); nx = dx / d; ny = dy / d;
                    if (o_torque && ny * g->gravity_dir > -0.5f)
                        continue;
                    if (o->one_side && ny * g->gravity_dir > -0.3f)
                        continue;
                    b->x += nx * (b->radius - d);
                    b->y += ny * (b->radius - d);
                    {
                        float vn = b->vx * nx + b->vy * ny;
                        if (vn < 0.0f) {
                            b->vx -= vn * nx;
                            b->vy -= vn * ny;
                        }
                    }
                    if (ny * g->gravity_dir < -0.5f) {
                        b->grounded = 1;
                        if (b->vy * g->gravity_dir > 0.0f) b->vy = 0.0f;
                    }
                }
            }
        }
        if (b->radius > 0.0f && point_in_body_g(g, o, b->x, b->y)) {
            float best_d2 = 1e18f, bcx = b->x, bcy = b->y;
            for (opi = 0; opi < onp; opi++) {
                int onv;
                const float (*ov)[2] = body_poly_verts(g, o, opi, &onv);
                for (k = 0; k < onv; k++) {
                    float x1, y1, x2, y2, cx, cy, dx, dy, d2;
                    Rb4Segment s;
                    poly_world_vert(o, ov, k, &x1, &y1);
                    poly_world_vert(o, ov, (k + 1) % onv, &x2, &y2);
                    memset(&s, 0, sizeof(s));
                    s.x1 = x1; s.y1 = y1; s.x2 = x2; s.y2 = y2;
                    closest_on_segment(b->x, b->y, &s, &cx, &cy);
                    dx = b->x - cx; dy = b->y - cy;
                    d2 = dx * dx + dy * dy;
                    if (d2 < best_d2) { best_d2 = d2; bcx = cx; bcy = cy; }
                }
            }
            if (best_d2 < 1e17f) {
                b->x = bcx; b->y = bcy - b->radius;
                b->grounded = 1;
                if (b->vy > 0.0f) b->vy = 0.0f;
            }
        }
    }
}

/* ---- juntas ---- */
static void joint_apply_corr(Rb4Body *b, float cx, float cy,
                             float anchor_lx, float anchor_ly)
{
    float ax, ay, rx, ry, r2;
    if (!b || b->dynamic != 2) return;
    body_anchor_world(b, anchor_lx, anchor_ly, &ax, &ay);
    rx = ax - b->x; ry = ay - b->y;
    r2 = rx * rx + ry * ry;
    /* v75: correcao posicional pura, limitada por iteracao.
     * Injetar velocidade (cx*30) fazia o carrinho cargo ganhar
     * energia a cada iteracao e explodir para cima parado. */
    if (cx > 24.0f) cx = 24.0f;
    if (cx < -24.0f) cx = -24.0f;
    if (cy > 24.0f) cy = 24.0f;
    if (cy < -24.0f) cy = -24.0f;
    b->x += cx; b->y += cy;
    if (r2 > 900.0f) {
        float dang = (rx * cy - ry * cx) / (r2 + 1600.0f);
        b->angle += dang * 57.2958f * 0.6f;
    }
}

static void joint_solve(Rb4Game *g, Rb4Joint *jt)
{
    Rb4Level *lv = &g->level;
    Rb4Body *a = jt->a >= 0 && jt->a < lv->body_count
                     ? &lv->bodies[jt->a] : NULL;
    Rb4Body *b = jt->b >= 0 && jt->b < lv->body_count
                     ? &lv->bodies[jt->b] : NULL;
    float ax, ay, bx, by;
    if (a) body_anchor_world(a, jt->anchor_ax, jt->anchor_ay, &ax, &ay);
    else { ax = jt->rest_x; ay = jt->rest_y; }
    if (b) body_anchor_world(b, jt->anchor_bx, jt->anchor_by, &bx, &by);
    else { bx = jt->rest_bx; by = jt->rest_by; }
    if (jt->type == RB4_JOINT_REVOLUTE || jt->type == RB4_JOINT_WELD) {
        float dx = bx - ax, dy = by - ay;
        float wa = body_weight(a), wb = body_weight(b);
        float sum = wa + wb;
        if (sum <= 0.0f) return;
        joint_apply_corr(a, dx * (wa / sum), dy * (wa / sum),
                         jt->anchor_ax, jt->anchor_ay);
        joint_apply_corr(b, -dx * (wb / sum), -dy * (wb / sum),
                         jt->anchor_bx, jt->anchor_by);
        /* v75: iguala a velocidade linear dos dois corpos na
         * junta (media ponderada): a gravidade do cargo nao
         * acumula vy enquanto a roda esta apoiada. */
        if (a && b && a->dynamic == 2 && b->dynamic == 2) {
            float mvx = (a->vx * wa + b->vx * wb) / sum;
            float mvy = (a->vy * wa + b->vy * wb) / sum;
            a->vx += (mvx - a->vx) * 0.5f;
            a->vy += (mvy - a->vy) * 0.5f;
            b->vx += (mvx - b->vx) * 1.0f;
            b->vy += (mvy - b->vy) * 1.0f;
        }
        /* v82 (P0): projecao radial da velocidade no ponto de
         * ancora. Sem ela, elo de corrente revolute ancorado no
         * mundo (ou no elo anterior) acumulava vy e a cadeia
         * inteira afundava (fases 32/33/35/42/43/44). Remove so
         * a componente radial (centro -> ancora) em relacao ao
         * outro lado; o balanco tangencial continua livre. */
        {
            Rb4Body *m[2]; float px_[2], py_[2], ovx[2], ovy[2];
            int k;
            m[0] = a; m[1] = b;
            px_[0] = ax; py_[0] = ay; px_[1] = bx; py_[1] = by;
            ovx[0] = b && b->dynamic == 2 ? b->vx : 0.0f;
            ovy[0] = b && b->dynamic == 2 ? b->vy : 0.0f;
            ovx[1] = a && a->dynamic == 2 ? a->vx : 0.0f;
            ovy[1] = a && a->dynamic == 2 ? a->vy : 0.0f;
            for (k = 0; k < 2; k++) {
                float rx, ry, r2, rel;
                Rb4Body *other = m[1 - k];
                if (!m[k] || m[k]->dynamic != 2) continue;
                /* So elo de corrente ou lado fixo/mundo: aplicar
                 * em plataforma/roda de carrinho levantava a roda
                 * da fase 12. */
                if (m[k]->kind != RB4_BODY_LINK && other &&
                    other->dynamic == 2)
                    continue;
                rx = px_[k] - m[k]->x; ry = py_[k] - m[k]->y;
                r2 = rx * rx + ry * ry;
                if (r2 < 16.0f) continue;
                rel = ((m[k]->vx - ovx[k]) * rx +
                       (m[k]->vy - ovy[k]) * ry) / r2;
                m[k]->vx -= rx * rel;
                m[k]->vy -= ry * rel;
            }
        }
        if (jt->type == RB4_JOINT_WELD && a && b) {
            /* Angulo relativo da montagem (restAngle). */
            float want = (a->dynamic == 2 ? b->angle - jt->rest_angle
                                          : a->angle + jt->rest_angle);
            Rb4Body *m = a->dynamic == 2 ? a : b;
            float cur = m->angle;
            float diff = want - cur;
            while (diff > 180.0f) diff -= 360.0f;
            while (diff < -180.0f) diff += 360.0f;
            m->angle += diff * 0.5f;
            m->ang_vel *= 0.6f;
        }
        if (jt->type == RB4_JOINT_REVOLUTE && jt->has_limits) {
            /* Limite relativo ao angulo inicial do corpo movel. */
            Rb4Body *m = (a && a->dynamic == 2) ? a :
                         (b && b->dynamic == 2) ? b : NULL;
            if (m) {
                /* v75: limites absolutos do XML (board1 nasce
                 * -15 com limite -30..0; somar init travava). */
                float lo = jt->limit_a * 57.2958f;
                float hi = jt->limit_b * 57.2958f;
                float t;
                if (lo > hi) { t = lo; lo = hi; hi = t; }
                if (m->angle < lo) {
                    m->angle = lo; if (m->ang_vel < 0) m->ang_vel = 0;
                }
                if (m->angle > hi) {
                    m->angle = hi; if (m->ang_vel > 0) m->ang_vel = 0;
                }
            }
        }
    } else if (jt->type == RB4_JOINT_PULLEY) {
        /* lenA + ratio*lenB = const, ancoras de teto estimadas
         * (XML nao traz ancoras; ver relatorio). */
        float ratio = jt->ratio != 0.0f ? jt->ratio : 1.0f;
        float dax = ax - jt->pulley_ax, day = ay - jt->pulley_ay;
        float dbx = bx - jt->pulley_bx, dby = by - jt->pulley_by;
        float la = sqrtf(dax * dax + day * day);
        float lb = sqrtf(dbx * dbx + dby * dby);
        float err, wa, wb, sum;
        if (la < 0.001f || lb < 0.001f || jt->pulley_const <= 0.0f)
            return;
        err = (la + ratio * lb) - jt->pulley_const;
        wa = body_weight(a); wb = body_weight(b);
        sum = wa + wb;
        if (sum <= 0.0f) return;
        joint_apply_corr(a, -dax / la * err * (wa / sum),
                         -day / la * err * (wa / sum),
                         jt->anchor_ax, jt->anchor_ay);
        joint_apply_corr(b, -dbx / lb * err * ratio * (wb / sum),
                         -dby / lb * err * ratio * (wb / sum),
                         jt->anchor_bx, jt->anchor_by);
        /* v82: projecao de velocidade da polia (mesma razao da
         * corda abaixo): sem ela a gravidade acumula vy e o
         * conjunto afunda com o tempo. */
        {
            float avx = a && a->dynamic == 2 ? a->vx : 0.0f;
            float avy = a && a->dynamic == 2 ? a->vy : 0.0f;
            float bvx = b && b->dynamic == 2 ? b->vx : 0.0f;
            float bvy = b && b->dynamic == 2 ? b->vy : 0.0f;
            float rel = (avx * dax + avy * day) / la +
                        ratio * (bvx * dbx + bvy * dby) / lb;
            if (a && a->dynamic == 2) {
                a->vx -= dax / la * rel * (wa / sum);
                a->vy -= day / la * rel * (wa / sum);
            }
            if (b && b->dynamic == 2) {
                b->vx -= dbx / lb * rel * ratio * (wb / sum);
                b->vy -= dby / lb * rel * ratio * (wb / sum);
            }
        }
        /* v105: curso da polia limitado (34: prancha afundava
         * 351px, saia da fase e nao recuperava). */
        {
            Rb4Body *m[2]; int k;
            m[0] = a; m[1] = b;
            for (k = 0; k < 2; k++) {
                if (!m[k] || m[k]->dynamic != 2) continue;
                if (m[k]->y > m[k]->init_y + 110.0f) {
                    m[k]->y = m[k]->init_y + 110.0f;
                    if (m[k]->vy > 0.0f) m[k]->vy = 0.0f;
                }
                if (m[k]->y < m[k]->init_y - 110.0f) {
                    m[k]->y = m[k]->init_y - 110.0f;
                    if (m[k]->vy < 0.0f) m[k]->vy = 0.0f;
                }
            }
        }
    } else if (jt->type == RB4_JOINT_GEAR) {
        /* Engrena as velocidades angulares das duas juntas
         * revolute j1/j2: w2 = ratio * w1 (fase 9, ratio -20). */
        Rb4Joint *j1 = jt->j1 >= 0 && jt->j1 < lv->joint_count
                           ? &lv->joints[jt->j1] : NULL;
        Rb4Joint *j2 = jt->j2 >= 0 && jt->j2 < lv->joint_count
                           ? &lv->joints[jt->j2] : NULL;
        Rb4Body *b1 = NULL, *b2 = NULL;
        if (j1) b1 = j1->a >= 0 && lv->bodies[j1->a].dynamic == 2
                         ? &lv->bodies[j1->a]
                         : (j1->b >= 0 ? &lv->bodies[j1->b] : NULL);
        if (j2) b2 = j2->a >= 0 && lv->bodies[j2->a].dynamic == 2
                         ? &lv->bodies[j2->a]
                         : (j2->b >= 0 ? &lv->bodies[j2->b] : NULL);
        if (b1 && b2 && b1 != b2 && jt->ratio != 0.0f) {
            /* v192 (Lucas img7 fase 9): gear posicional
             * Box2D. ratio -20: theta_jump = theta_cross/20
             * (rampa cheia = girar a manivela -400 graus).
             * O codigo antigo fazia w2 = -20*w1 (fator -400
             * errado, so velocidade). Impor posicao a cada
             * iteracao, com reacao travando a manivela no
             * limite da plataforma, segura a rampa contra
             * o peso do jogador. */
            float esc = -1.0f / jt->ratio; /* 1/20 */
            float lo = -1e18f, hi = 1e18f, want;
            if (j2 && j2->has_limits) {
                lo = j2->limit_a * 57.2958f;
                hi = j2->limit_b * 57.2958f;
                if (lo > hi) { float t = lo; lo = hi; hi = t; }
            }
            want = b1->angle * esc;
            if (want < lo) want = lo;
            if (want > hi) want = hi;
            b2->angle = want;
            b2->ang_vel = b1->ang_vel * esc;
            /* reacao: manivela nao passa do limite */
            if (esc != 0.0f) {
                float blo = lo / esc, bhi = hi / esc;
                if (blo > bhi) { float t = blo; blo = bhi; bhi = t; }
                if (b1->angle < blo) {
                    b1->angle = blo;
                    if (b1->ang_vel < 0.0f) b1->ang_vel = 0.0f;
                }
                if (b1->angle > bhi) {
                    b1->angle = bhi;
                    if (b1->ang_vel > 0.0f) b1->ang_vel = 0.0f;
                }
            }
        }
    } else if (jt->type == RB4_JOINT_ROPE ||
               jt->type == RB4_JOINT_DISTANCE) {
        float dx = bx - ax, dy = by - ay;
        float d = sqrtf(dx * dx + dy * dy);
        float target = jt->max_len;
        float wa, wb, sum, diff;
        if (target <= 0.0f || d < 0.001f) return;
        if (jt->type == RB4_JOINT_ROPE && d < target - 0.5f) return;
        diff = (d - target) / d;
        wa = body_weight(a); wb = body_weight(b);
        sum = wa + wb;
        if (sum <= 0.0f) return;
        /* v165 (Lucas: plataformas de corrente 12% mais
         * flexiveis): a corda rigida (correcao total x16
         * iteracoes) nao cedia nada com o peso do jogador
         * (ponte da fase 4: afunda 26,8 px vazia e so
         * +0,2 px com ele). Nos sistemas de plataforma
         * pendurada (elo kind LINK ou plataforma larga,
         * exceto beamPlat) a correcao e parcial: a corda
         * estica um pouco sob carga e balanca mais. */
        {
            /* v191 (auditoria: plataformas de corda afundando
             * 28-56 px paradas): o afundamento idle e segurado
             * pela gravidade reduzida + mola anti-afundamento
             * sem o jogador (ver integracao); a correcao parcial
             * de 0,83 (v165) fica p/ a flexibilidade com peso. */
            float soft = 0.83f;
            if (diff > 0.0f || jt->type == RB4_JOINT_DISTANCE) {
                joint_apply_corr(a, dx * diff * soft * (wa / sum),
                                 dy * diff * soft * (wa / sum),
                                 jt->anchor_ax, jt->anchor_ay);
                joint_apply_corr(b, -dx * diff * soft * (wb / sum),
                                 -dy * diff * soft * (wb / sum),
                                 jt->anchor_bx, jt->anchor_by);
            }
        }
        /* v82 (P0 auditoria): projecao de velocidade ao longo da
         * corda. So a correcao posicional (cap 24 px/iteracao)
         * nao segurava a cadeia: a gravidade acumulava vy ate a
         * terminal e pontes/plataformas suspensas caiam sozinhas
         * em segundos (14 fases). Remove a componente que afasta
         * os corpos (corda esticada) ou qualquer componente ao
         * longo do eixo (distance, rigida). */
        {
            float nx = dx / d, ny = dy / d;
            float avx = a && a->dynamic == 2 ? a->vx : 0.0f;
            float avy = a && a->dynamic == 2 ? a->vy : 0.0f;
            float bvx = b && b->dynamic == 2 ? b->vx : 0.0f;
            float bvy = b && b->dynamic == 2 ? b->vy : 0.0f;
            float rel = (bvx - avx) * nx + (bvy - avy) * ny;
            if (jt->type == RB4_JOINT_DISTANCE || rel > 0.0f) {
                if (a && a->dynamic == 2) {
                    a->vx += nx * rel * (wa / sum);
                    a->vy += ny * rel * (wa / sum);
                }
                if (b && b->dynamic == 2) {
                    b->vx -= nx * rel * (wb / sum);
                    b->vy -= ny * rel * (wb / sum);
                }
            }
        }
    } else if (jt->type == RB4_JOINT_PRISMATIC) {
        Rb4Body *m = (a && body_movable(a)) ? a :
                     (b && body_movable(b)) ? b : NULL;
        float ex = jt->axis_x, ey = jt->axis_y;
        float el = sqrtf(ex * ex + ey * ey);
        float dx, dy, along, perp_x, perp_y;
        if (!m || el < 0.001f) return;
        if (m->kind == RB4_BODY_BUTTON || m->kind == RB4_BODY_DOOR ||
            m->kind == RB4_BODY_HAMMER || (m->flag & 8))
            return;
        /* v99: plataforma de motor roteirizada (53): clamp relativo
         * ao init prendia plat1/plat2; scripted ja fixa a posicao. */
        if (m->kind == 0 && jt->has_motor) return;
        ex /= el; ey /= el;
        dx = m->x - m->init_x; dy = m->y - m->init_y;
        along = dx * ex + dy * ey;
        perp_x = dx - along * ex; perp_y = dy - along * ey;
        m->x -= perp_x; m->y -= perp_y;
        if (jt->has_limits) {
            float lo = jt->limit_a < jt->limit_b ? jt->limit_a
                                                 : jt->limit_b;
            float hi = jt->limit_a > jt->limit_b ? jt->limit_a
                                                 : jt->limit_b;
            if (along < lo) {
                m->x += (lo - along) * ex;
                m->y += (lo - along) * ey;
            }
            if (along > hi) {
                m->x += (hi - along) * ex;
                m->y += (hi - along) * ey;
            }
        }
        m->angle = m->init_angle;
        m->ang_vel = 0.0f;
        /* v82: velocidade perpendicular ao eixo nao acumula
         * (posicional ja removia o deslocamento); encostado no
         * limite, a velocidade para fora tambem zera. */
        if (m->dynamic == 2) {
            float va = m->vx * ex + m->vy * ey;
            m->vx = va * ex; m->vy = va * ey;
            if (jt->has_limits) {
                float lo = jt->limit_a < jt->limit_b ? jt->limit_a
                                                     : jt->limit_b;
                float hi = jt->limit_a > jt->limit_b ? jt->limit_a
                                                     : jt->limit_b;
                if ((along <= lo + 0.5f && va < 0.0f) ||
                    (along >= hi - 0.5f && va > 0.0f)) {
                    m->vx = 0.0f; m->vy = 0.0f;
                }
            }
        }
    }
}

static Rb4Joint *body_joint(Rb4Game *g, int idx, int type)
{
    int j;
    for (j = 0; j < g->level.joint_count; j++) {
        Rb4Joint *jt = &g->level.joints[j];
        if (jt->type == type && (jt->a == idx || jt->b == idx))
            return jt;
    }
    return NULL;
}

/* v105: primeira junta do tipo COM motor (roundWood1/2 da 12:
 * a primeira revolute e o elo sem motor, o motor nunca girava). */
/* v116: quantas juntas do tipo ligam no corpo. */
static int body_joint_count(Rb4Game *g, int idx, int type)
{
    int j, n = 0;
    for (j = 0; j < g->level.joint_count; j++) {
        Rb4Joint *jt = &g->level.joints[j];
        if (jt->type == type && (jt->a == idx || jt->b == idx)) n++;
    }
    return n;
}
static Rb4Joint *body_joint_motor(Rb4Game *g, int idx, int type)
{
    int j;
    for (j = 0; j < g->level.joint_count; j++) {
        Rb4Joint *jt = &g->level.joints[j];
        if (jt->type == type && jt->has_motor &&
            (jt->a == idx || jt->b == idx))
            return jt;
    }
    return NULL;
}

static int player_on_body(Rb4Game *g, const Rb4Body *b)
{
    float r = g->level.player_radius;
    float hw, hh;
    body_half_g(g, b, &hw, &hh);
    return g->px > b->x - hw - r * 0.5f &&
           g->px < b->x + hw + r * 0.5f &&
           fabsf((g->py + r * g->gravity_dir) -
                 (b->y - hh * g->gravity_dir)) < 34.0f;
}

/* v191: peso do jogador sobre a cadeia (elo/plataforma de
 * corda perto dele): com peso, gravidade cheia e sem mola
 * anti-afundamento -- cede/bascula como aprovado (v165/170);
 * idle, a corda sustenta na altura do desenho. */
static int player_weight_on_rope(Rb4Game *g, const Rb4Body *b)
{
    int i;
    if (!g->grounded) return 0;
    /* jogador apoiado numa plataforma larga de corda perto
     * desta cadeia (elos nao tem o jogador em cima deles) */
    for (i = 0; i < g->level.body_count; i++) {
        Rb4Body *o = &g->level.bodies[i];
        if (o->w >= o->h * 2.0f && !o->sensor &&
            fabsf(o->x - b->x) < 760.0f &&
            fabsf(o->y - b->y) < 320.0f &&
            body_joint(g, i, RB4_JOINT_ROPE) &&
            player_on_body(g, o))
            return 1;
    }
    return 0;
}

static int rects_overlap(float ax, float ay, float aw, float ah,
                         float bx, float by, float bw, float bh)
{
    return fabsf(ax - bx) < (aw + bw) * 0.5f &&
           fabsf(ay - by) < (ah + bh) * 0.5f;
}

static void move_toward(Rb4Body *b, float tx, float ty,
                        float speed, float dt)
{
    float dx = tx - b->x, dy = ty - b->y;
    float d = sqrtf(dx * dx + dy * dy);
    float step = speed * dt;
    if (d > 0.01f) {
        float f = step / d > 1.0f ? 1.0f : step / d;
        b->vx = dx * f / dt; b->vy = dy * f / dt;
        b->x += dx * f; b->y += dy * f;
    } else b->vx = b->vy = 0.0f;
}

/* Contato com botao/presser: jogador, caixa, pedra, corpo
 * dinamico e inimigo acionam (Button m2 e Presser m3). */
/* v137: contato so do jogador (histerese do presser). */
static int player_button_contact(Rb4Game *g, Rb4Body *b)
{
    Rb4Level *lv = &g->level;
    float hw, hh;
    body_half_g(g, b, &hw, &hh);
    return rects_overlap(g->px, g->py, lv->player_radius * 2.0f,
                         lv->player_radius * 2.0f,
                         b->init_x, b->init_y,
                         hw * 2.0f + 12.0f + (hh > hw ? 40.0f : 0.0f),
                         hh * 2.0f + 12.0f + (hh > hw ? 16.0f : 0.0f));
}

static int button_contact(Rb4Game *g, Rb4Body *b)
{
    Rb4Level *lv = &g->level;
    float hw, hh;
    int j;
    /* v75: sobreposicao real (+6 px de margem), sem retangulo
     * inflado 2,2x que fazia a plataforma hide vizinha apertar
     * o proprio botao (fases 26/29). */
    body_half_g(g, b, &hw, &hh);
    /* v115: botao oval vertical de parede (26 button4, 29
     * button2): encostado na parede o jogador para a dx=53 do
     * centro e o pulo do chao chega a dy=77..83, fora do
     * retangulo +6px -- a 29 nunca apertava e a 26 so quicando
     * no ninja (matar o ninja antes = softlock ate morrer).
     * Margem maior so no contato do jogador com oval vertical;
     * hide vizinha nao e jogador, 26/29 idle seguem sem
     * auto-aperto. */
    if (rects_overlap(g->px, g->py, lv->player_radius * 2.0f,
                      lv->player_radius * 2.0f,
                      b->init_x, b->init_y,
                      hw * 2.0f + 12.0f + (hh > hw ? 40.0f : 0.0f),
                      hh * 2.0f + 12.0f + (hh > hw ? 16.0f : 0.0f)))
        return 1;
    for (j = 0; j < lv->crate_count; j++) {
        Rb4Crate *c = &lv->crates[j];
        if (rects_overlap(c->x + c->w * 0.5f, c->y + c->h * 0.5f,
                          c->w, c->h, b->init_x, b->init_y,
                          hw * 2.0f + 12.0f, hh * 2.0f + 12.0f))
            return 1;
    }
    for (j = 0; j < lv->special_count; j++) {
        Rb4Special *sp = &lv->specials[j];
        if (sp->type == RB4_SPECIAL_BOULDER &&
            rects_overlap(sp->x, sp->y, sp->r * 2.0f, sp->r * 2.0f,
                          b->init_x, b->init_y,
                          hw * 2.0f + 12.0f, hh * 2.0f + 12.0f))
            return 1;
    }
    for (j = 0; j < lv->body_count; j++) {
        Rb4Body *o = &lv->bodies[j];
        float ohw, ohh;
        if (o == b || o->sensor || o->dynamic != 2 ||
            o->kind == RB4_BODY_BUTTON)
            continue;
        /* Alvo do proprio botao e plataforma roteirizada nao
         * sao peso: so corpo dinamico livre apoiado em cima. */
        if ((b->button_id > 0 &&
             (o->button_id == b->button_id ||
              o->alt_button_id == b->button_id)) ||
            /* v147: hide auto-ciclo e plataforma roteirizada,
             * nao peso (hide2/3 da 29 apertavam o button2
             * vizinho e estendiam o hide1 sozinhos). */
            o->auto_cycle || o->system == 3 ||
            (o->flag & 8) || (o->flag & 16) ||
            o->kind == RB4_BODY_DOOR || o->kind == RB4_BODY_HAMMER)
            continue;
        body_half_g(g, o, &ohw, &ohh);
        /* v113: disco encostado de lado no botao oval vertical
         * tambem aperta (18/20/22/25: so peso por cima nunca
         * contava, fundo ~62px abaixo do topo). Sobreposicao
         * real +6px, como jogador/caixa/pedra; alvo/roteirizado
         * ja excluidos acima (26/29 idle conferidos no teste). */
        if (rects_overlap(o->x, o->y, ohw * 2.0f, ohh * 2.0f,
                          b->init_x, b->init_y,
                          hw * 2.0f + 12.0f, hh * 2.0f + 12.0f))
            return 1;
        if (fabsf(o->x - b->init_x) < hw + ohw &&
            (o->y + ohh * g->gravity_dir -
             (b->init_y - hh * g->gravity_dir)) *
                    g->gravity_dir > -14.0f &&
            (o->y + ohh * g->gravity_dir -
             (b->init_y - hh * g->gravity_dir)) *
                    g->gravity_dir < 22.0f)
            return 1;
    }
    /* v101/v102: inimigo nao aciona Button m2 nem presser m3
     * (18/23 abriam e 43/44 alternavam laser sozinhos no tombo
     * da patrulha). Peso continua jogador/caixa/pedra/disco. */
    return 0;
}

/* v166 (Lucas fase 10: carrinho indo reto): descida da
 * linha das tabuas da tirolesa por avanco (centros dos
 * placements bridge1 da fase 10), interpolacao linear. */
static float basket_dy(float want)
{
    static const float xs[7] = {0,132,307,488,665,844,880};
    static const float ys[7] = {0,31.6f,70.7f,104.1f,130.6f,151.2f,154.7f};
    int i;
    if (want <= 0.0f) return 0.0f;
    if (want >= 880.0f) return 154.7f;
    for (i = 1; i < 7; i++)
        if (want <= xs[i])
            return ys[i-1] + (ys[i]-ys[i-1]) *
                   (want - xs[i-1]) / (xs[i] - xs[i-1]);
    return 154.7f;
}
/* v176 frente D (Lucas fase 4): limites de curso do andaime
 * (plane1 4/12) pelas paredes do terreno, e gate de subida.
 * lo comecava em 0: empurrar p/ a esquerda (fase 12, o
 * jeito do original) nunca movia o carrinho. */
static void scaffold_limits(Rb4Game *g, const Rb4Body *b,
                            float *lo, float *hi)
{
    Rb4Level *lv = &g->level;
    int si;
    *lo = -520.0f; *hi = 520.0f;
    for (si = 0; si < lv->segment_count; si++) {
        const Rb4Segment *sg = &lv->segments[si];
        float sdx = fabsf(sg->x2 - sg->x1);
        float sdy = fabsf(sg->y2 - sg->y1);
        float my = b->y + b->h * 0.5f, sx, lim;
        if (sdy < sdx * 0.8f) continue;
        if (my < (sg->y1 < sg->y2 ? sg->y1 : sg->y2) ||
            my > (sg->y1 > sg->y2 ? sg->y1 : sg->y2))
            continue;
        sx = sg->x1 + (sg->x2 - sg->x1) *
             (my - sg->y1) / (sg->y2 - sg->y1);
        if (sx > b->init_x + b->w) {
            lim = sx - (b->init_x + b->w);
            if (lim < *hi) *hi = lim;
        } else if (sx < b->init_x) {
            lim = sx - b->init_x;
            if (lim > *lo) *lo = lim;
        }
    }
}
/* Subir pelo X/prancha so depois de empurrar o carrinho ate
 * a parede (fase 4 direita, fase 12 esquerda), como no
 * original. Antes disso a prancha e solida: pular no
 * carrinho nao sobe por cima dele; o caminho e entrar no
 * meio e empurrar as rodas por dentro. */
static int scaffold_climb_ready(Rb4Game *g, const Rb4Body *b)
{
    /* v191: curso guardado em move_pos (b->x gira com o
     * conjunto ao seguir a pista). */
    float lo, hi, dx = b->move_pos;
    if (fabsf(dx) < 40.0f) return 0;
    scaffold_limits(g, b, &lo, &hi);
    return dx >= hi - 24.0f || dx <= lo + 24.0f;
}
/* Apoio sob um ponto da base de um corpo (terreno ou topo
 * de outro corpo), p/ o tombo de corpo largo livre abaixo. */
static int body_support_near(Rb4Game *g, const Rb4Body *b,
                             float x, float bottom_y)
{
    Rb4Level *lv = &g->level;
    int i;
    for (i = 0; i < lv->segment_count; i++) {
        const Rb4Segment *sg = &lv->segments[i];
        float lo = sg->x1 < sg->x2 ? sg->x1 : sg->x2;
        float hi = sg->x1 > sg->x2 ? sg->x1 : sg->x2;
        float sy;
        if (hi - lo < 4.0f || x < lo || x > hi) continue;
        if (fabsf(sg->y2 - sg->y1) > (hi - lo) * 1.2f)
            continue; /* parede nao apoia */
        if (v73_schema(g) &&
            !filter_collide(g, b->cat, b->mask,
                            sg->cat, sg->mask))
            continue;
        sy = sg->y1 + (sg->y2 - sg->y1) *
             (x - sg->x1) / (sg->x2 - sg->x1);
        if ((sy - bottom_y) * g->gravity_dir >= -8.0f &&
            (sy - bottom_y) * g->gravity_dir <= 20.0f)
            return 1;
    }
    for (i = 0; i < lv->body_count; i++) {
        const Rb4Body *o = &lv->bodies[i];
        float mnx = 1e18f, mxx = -1e18f, mny = 1e18f;
        int pi, np;
        if (o == b || o->sensor) continue;
        if (!filter_collide(g, b->cat, b->mask,
                            o->cat, o->mask))
            continue;
        if (o->radius > 0.0f) {
            mnx = o->x - o->radius; mxx = o->x + o->radius;
            mny = o->y - o->radius * g->gravity_dir;
        } else {
            np = body_poly_total(g, o);
            for (pi = 0; pi < np; pi++) {
                int nv, j;
                const float (*v)[2] =
                    body_poly_verts(g, o, pi, &nv);
                for (j = 0; j < nv; j++) {
                    float vx, vy;
                    poly_world_vert(o, v, j, &vx, &vy);
                    if (vx < mnx) mnx = vx;
                    if (vx > mxx) mxx = vx;
                    if ((vy - mny) * g->gravity_dir < 0.0f)
                        mny = vy;
                }
            }
            if (mxx < mnx) continue;
        }
        if (x >= mnx && x <= mxx &&
            (mny - bottom_y) * g->gravity_dir >= -8.0f &&
            (mny - bottom_y) * g->gravity_dir <= 20.0f)
            return 1;
    }
    return 0;
}
static void update_bodies(Rb4Game *g, float dt)
{
    Rb4Level *lv = &g->level;
    int i, j, iter, sub;
    for (i = 0; i < lv->body_count; i++) {
        Rb4Body *b = &lv->bodies[i];
        b->prev_x = b->x; b->prev_y = b->y; b->prev_angle = b->angle;
    }
    /* v226 (Lucas foto fase 6): rodas do cargo nao giravam
     * ("parece PNG") -- so as do andaime roteirizado
     * giravam. Roda presa por junta revolute a um cargo
     * gira com a velocidade dele (vx/raio). */
    for (i = 0; i < lv->body_count; i++) {
        Rb4Body *b = &lv->bodies[i];
        Rb4Joint *rj;
        int oi;
        if (b->kind != RB4_BODY_WHEEL) continue;
        rj = body_joint(g, i, RB4_JOINT_REVOLUTE);
        if (!rj) continue;
        oi = rj->a == i ? rj->b : rj->a;
        if (oi < 0 || oi >= lv->body_count) continue;
        if (lv->bodies[oi].kind != RB4_BODY_CRATE) continue;
        if (b->w > 4.0f)
            b->angle += lv->bodies[oi].vx * dt *
                        114.5916f / b->w;
        if (b->angle > 360.0f) b->angle -= 360.0f;
        if (b->angle < -360.0f) b->angle += 360.0f;
    }
    /* ---- botoes ---- */
    for (i = 0; i < lv->body_count; i++) {
        Rb4Body *b = &lv->bodies[i];
        int pressed;
        if (b->kind != RB4_BODY_BUTTON) continue;
        pressed = button_contact(g, b);
        if (b->system == 2) {
            /* v110: histerese do presser (fase 40 sob a
             * prensa: a ejecao quebrava e refazia o contato
             * e alternava de volta com o jogador parado).
             * Apos alternar, so rearma quando o jogador sai
             * da area expandida do presser sem peso em cima. */
            float hw, hh, r = lv->player_radius;
            body_half_g(g, b, &hw, &hh);
            /* v137: histerese so quando quem alternou foi o
             * jogador (disco/caixa armava e o 1o pisao perto
             * era ignorado, presser afundado sem peso 41/43/44). */
            if (pressed && !b->pressed &&
                player_button_contact(g, b)) b->presser_hold = 1;
            if (b->presser_hold && !pressed &&
                (fabsf(g->px - b->init_x) > hw + r + 62.0f ||
                 fabsf(g->py - b->init_y) > hh + r + 90.0f))
                b->presser_hold = 0;
            if (b->presser_hold) pressed = 1;
        }
        if (pressed && !b->pressed)
            g->audio_events |= RB4_SFX_SWITCH;
        if (b->system == 2) {
            /* Presser m3: pisar liga/desliga o alvo. */
            if (pressed && !b->pressed) b->latched = !b->latched;
            b->state = b->latched;
        } else if (b->hold) {
            /* Button hold: timer que acumula ao repressionar.
             * v102: delay vem do alvo hide (link platform);
             * padrao fixo de 2 s encurtava 23/24 e alongava 22.
             * Porta ja consome o proprio delay, nao dobra. */
            float delay = b->delay > 0.05f ? b->delay : 2.0f;
            {
                int li, porta_com_delay = 0, plataforma = 0;
                for (li = 0; li < lv->button_link_count; li++) {
                    Rb4ButtonLink *l = &lv->button_links[li];
                    if (!(l->button_body == i ||
                          (b->button_id > 0 &&
                           l->button_id == b->button_id)))
                        continue;
                    if (l->target_kind == 2) {
                        plataforma = 1;
                        if (l->delay > 0.05f) delay = l->delay;
                        /* v145: link alt-flank sem delay (fase
                         * 24, button2->hide1) usa o delay do
                         * alvo, como diz o comentario v102;
                         * antes caia no padrao 2,0 s em vez
                         * dos 2,5 s dos dados. */
                        else if (l->target_body >= 0 &&
                                 l->target_body < lv->body_count &&
                                 lv->bodies[l->target_body].delay >
                                     0.05f)
                            delay =
                                lv->bodies[l->target_body].delay;
                    }
                    if (l->target_kind == 1 && l->delay > 0.05f)
                        porta_com_delay = 1;
                }
                /* v116: porta ja consome o proprio delay ao
                 * fechar; o padrao de 2 s dobrava (23: 9 s
                 * em vez dos 7 s do dado). */
                if (porta_com_delay && !plataforma) delay = 0.0f;
            }
            if (pressed && !b->pressed) {
                b->timer += delay;
                if (b->timer > delay * 3.0f) b->timer = delay * 3.0f;
            }
            if (pressed && b->timer < delay) b->timer = delay;
            if (!pressed && b->timer > 0.0f) b->timer -= dt;
            b->state = pressed || b->timer > 0.0f;
        } else {
            /* Button permanente: acionou, fica. */
            if (pressed) b->latched = 1;
            b->state = b->latched;
        }
        b->pressed = pressed;
    }
    /* ---- portas de botao (m2) ---- */
    for (i = 0; i < lv->body_count; i++) {
        Rb4Body *b = &lv->bodies[i];
        Rb4Body *btn;
        int active = 0;
        if (b->kind != RB4_BODY_DOOR || !(b->flag & 4)) continue;
        btn = find_button(g, b->button_id > 0 ? b->button_id : b->id, 1);
        if (btn && btn->state) active = 1;
        btn = find_button(g, b->alt_button_id, 1);
        if (btn && btn->state) active = 1;
        { int was = b->state;
          if (active) { b->state = 1; b->t = b->delay; }
          else if (b->t > 0.0f) { b->t -= dt; b->state = 1; }
          else b->state = 0;
          /* v111: gate pelo retangulo visivel (porta a
           * ~3060 px emitia DOOR_SLIDE no spawn da 23). */
          if (b->state != was && /* v118: recorte do zoom */
              sfx_visivel(g, b->x, b->y))
              g->audio_events |= RB4_SFX_DOOR_SLIDE; }
    }
    try_open_key_doors(g);

    /* ---- corpos roteirizados ---- */
    for (i = 0; i < lv->body_count; i++) {
        Rb4Body *b = &lv->bodies[i];
        Rb4Joint *pj = body_joint(g, i, RB4_JOINT_PRISMATIC);
        int scripted = 0;
        if ((strcmp(b->name, "upPlane") == 0 ||
             strcmp(b->name, "middlePlane") == 0) &&
            lv->id == 9) {
            /* v103: mesa em T da fase 9 nao colapsa sozinha. */
            b->x = b->init_x; b->y = b->init_y;
            b->vx = b->vy = 0.0f; scripted = 1;
        } else if ((strcmp(b->name, "motorPlane") == 0 ||
             strcmp(b->name, "basket") == 0 ||
             (strcmp(b->name, "plane1") == 0 && b->w > 120.0f &&
              b->h > 120.0f &&
              lv->id <= 15)) && b->dynamic == 2) {
            /* v103: mecanismos mortos das fases 4/5/10/12.
             * motorPlane (5): carrinho do trilho avanca com o
             * jogador em cima ate o plato direito; basket (10):
             * tirolesa desliza pelo cabo ao entrar; plane1
             * andaime (4/12): empurravel no chao, rodas juntas.
             * Conjunto segue por offset do init. */
            int is_basket = strcmp(b->name, "basket") == 0;
            int is_scaffold = strcmp(b->name, "plane1") == 0;
            float travel = is_basket ? 880.0f :
                           is_scaffold ? 520.0f : 720.0f;
            float spd = is_basket ? 230.0f :
                        is_scaffold ? 95.0f : 150.0f;
            float dx = is_scaffold ? b->move_pos
                                   : b->x - b->init_x;
            float want = dx;
            int k;
            if (is_scaffold) {
                /* v165 (Lucas fase 4: carrinho nao empurra,
                 * parece parede, bola flutuando): b->x e a
                 * BORDA ESQUERDA do andaime (poligono 0..210),
                 * nao o centro. A logica antiga tratava b->x
                 * como centro: o jogador cruzava a borda, o
                 * empurrao parava e ele atravessava a
                 * estrutura subindo na roda. Agora empurra
                 * encostado em qualquer poste (dentro ou
                 * fora da estrutura, abaixo da prancha) e o
                 * curso para nas paredes do terreno (fase 4
                 * penhasco a ~145 px, fase 12 ja encostado). */
                float left = b->init_x + dx;
                float right = left + b->w;
                float r = lv->player_radius;
                float lo, hi;
                scaffold_limits(g, b, &lo, &hi);
                if (lo < -travel) lo = -travel;
                if (hi > travel) hi = travel;
                /* v166 (Lucas fase 4): carrinho so move com o
                 * jogador DENTRO, no meio, empurrando as
                 * rodas por dentro. Por fora/perto nao move. */
                {
                    float wc_l = left + 35.3f, wc_r = right - 36.7f;
                    float wc_y = b->y + 165.0f;
                    int inside = g->grounded &&
                        g->px > wc_l && g->px < wc_r &&
                        fabsf(g->py - wc_y) < 48.0f;
                    int push_r = inside && g->input_axis > 0.3f &&
                        g->px > wc_r - r - 19.5f - 16.0f;
                    int push_l = inside && g->input_axis < -0.3f &&
                        g->px < wc_l + r + 19.5f + 16.0f;
                    if (push_r || push_l) {
                    /* roda solida por dentro: jogador nao
                     * atravessa a roda que empurra */
                    if (push_r && g->px > wc_r - r - 19.5f)
                        g->px = wc_r - r - 19.5f;
                    if (push_l && g->px < wc_l + r + 19.5f)
                        g->px = wc_l + r + 19.5f;
                    want = dx + (push_r ? spd : -spd) * dt;
                    /* jogador acompanha o ritmo do carrinho */
                    if (g->vx > spd + 60.0f) g->vx = spd + 60.0f;
                    if (g->vx < -spd - 60.0f) g->vx = -spd - 60.0f;
                    } else if (g->grounded &&
                               g->px > left && g->px < right &&
                               g->py < b->y + 60.0f) {
                        /* v194 (fase 12 impossivel): com o
                         * jogador no topo, o andaime rola por
                         * gravidade ladeira abaixo (angulo da
                         * pista, param2), como no original --
                         * empurrar p/ esquerda subindo, subir
                         * nele e ele volta descendo. */
                        float roll = b->param2 * 12.0f;
                        if (roll > 110.0f) roll = 110.0f;
                        if (roll < -110.0f) roll = -110.0f;
                        want = dx + roll * dt;
                        /* jogador no topo vai junto */
                        g->px += want - dx;
                        g->py += (want - dx) *
                            tanf(b->param2 * (float)M_PI / 180.0f);
                    }
                }
                if (want < lo) want = lo;
                if (want > hi) want = hi;
            } else {
                int aboard = player_on_body(g, b) ||
                    (is_basket &&
                     fabsf(g->px - b->x) < b->w * 0.5f + 20.0f &&
                     fabsf(g->py - b->y) < b->h + 46.0f);
                if (aboard) b->state = 1;
                /* v192 (Lucas img5 fase 5): motorPlane tem motor
                 * nas engrenagens e vai/volta sozinho, sem
                 * esperar o jogador subir. Basket mantem o gate. */
                if (!is_basket) {
                    if (b->cycle_dir == 0) b->cycle_dir = 1;
                    want = dx + spd * (float)b->cycle_dir * dt;
                    if (want >= travel) {
                        want = travel; b->cycle_dir = -1;
                    }
                    if (want <= 0.0f) {
                        want = 0.0f; b->cycle_dir = 1;
                    }
                }
                /* v106: saiu vivo, pausa no lugar (nao completa
                 * o curso sozinho e deixa o jogador sem ele).
                 * v137: mas se voltou vivo e assentado ao plato
                 * inicial, o mecanismo retorna (cesta 10/carrinho
                 * 5 pausados sobre o vao encalhavam sem retorno). */
                else if (b->state && aboard) want = dx + spd * dt;
                else if (b->state && g->grounded &&
                         g->px < b->init_x && dx > 0.0f) {
                    want = dx - spd * dt;
                    if (want <= 0.0f) { want = 0.0f; b->state = 0; }
                }
                else if (b->state) want = dx;
                else want = 0.0f;
            }
            if (!is_scaffold && want < 0.0f) want = 0.0f;
            if (!is_scaffold && want > travel) want = travel;
            b->vx = dt > 0.0f ? (want - dx) / dt : 0.0f;
            b->vy = (is_basket && dt > 0.0f)
                        ? (basket_dy(want) - basket_dy(dx)) / dt
                        : 0.0f; /* v166: segue as tabuas */
            if (is_scaffold) {
                /* v191 (Lucas fase 4: carrinho reto/flutuando):
                 * curso em x e empurrar por dentro intocados,
                 * mas y/angulo derivam da pista sob cada roda:
                 * centro da roda = superficie - raio, angulo =
                 * atan2(surfR-surfL, distancia entre rodas),
                 * suavizado. Conjunto gira em torno do meio
                 * entre as rodas, apoiado sem flutuar/enterrar. */
                float wl_x = b->init_x + want + 35.3f;
                float wr_x = b->init_x + want + b->w - 36.7f;
                float wheel_y0 = b->init_y + 165.0f;
                float surf_l, surf_r, dy_t = 0.0f, ang_t = 0.0f;
                float dy_cur = b->prev_y - b->init_y;
                float ang_cur = b->prev_angle;
                float piv_x, piv_y, rad, cs, sn, ox, oy;
                int ok_l = rb4_terrain_surface_y(
                    g, wl_x, wheel_y0 - 70.0f, wheel_y0 + 110.0f,
                    &surf_l);
                int ok_r = rb4_terrain_surface_y(
                    g, wr_x, wheel_y0 - 70.0f, wheel_y0 + 110.0f,
                    &surf_r);
                if (ok_l && ok_r) {
                    dy_t = ((surf_l - 20.0f) + (surf_r - 20.0f)) *
                           0.5f - wheel_y0;
                    ang_t = atan2f(surf_r - surf_l,
                                   wr_x - wl_x) * 57.2958f;
                } else if (ok_l || ok_r) {
                    dy_t = ((ok_l ? surf_l : surf_r) - 20.0f) -
                           wheel_y0;
                }
                if (dy_t > 90.0f) dy_t = 90.0f;
                if (dy_t < -90.0f) dy_t = -90.0f;
                if (ang_t > 20.0f) ang_t = 20.0f;
                if (ang_t < -20.0f) ang_t = -20.0f;
                /* estado suavizado guardado em param1/param2
                 * (dy/angulo do conjunto; reset no v71_reset) */
                dy_cur = b->param1;
                ang_cur = b->param2;
                dy_cur += (dy_t - dy_cur) * 0.25f;
                ang_cur += (ang_t - ang_cur) * 0.25f;
                b->vy = dt > 0.0f
                    ? (dy_cur - b->param1) / dt : 0.0f;
                b->param1 = dy_cur;
                b->param2 = ang_cur;
                b->move_pos = want;
                piv_x = b->init_x + want + (35.3f + b->w - 36.7f) * 0.5f;
                piv_y = wheel_y0 + dy_cur;
                rad = ang_cur * (float)M_PI / 180.0f;
                cs = cosf(rad); sn = sinf(rad);
                ox = b->init_x - (b->init_x +
                     (35.3f + b->w - 36.7f) * 0.5f);
                oy = b->init_y - wheel_y0;
                b->x = piv_x + ox * cs - oy * sn;
                b->y = piv_y + ox * sn + oy * cs;
                b->angle = ang_cur;
                b->ang_vel = 0.0f;
                /* rodas na mesma transformacao (abaixo) */
                b->t = dy_cur;
            } else {
                b->x = b->init_x + want;
                b->y = b->init_y +
                       (is_basket ? basket_dy(want) : 0.0f);
            }
            /* v103: jogador dentro da cesta vai junto. */
            if (is_basket && want != dx &&
                fabsf(g->px - (b->init_x + dx)) < b->w * 0.5f + 30.0f &&
                fabsf(g->py - b->y) < b->h + 60.0f) {
                g->px += want - dx;
                g->py += basket_dy(want) - basket_dy(dx);
            }
            /* v194 (fase 10): segurar direita dentro da cesta
             * derrubava o jogador no fosso; dentro dela, o
             * jogador fica contido nas paredes da cesta. */
            if (is_basket && b->state && want != dx && g->grounded &&
                g->jump_buffer_timer <= 0.0f && g->vy > -80.0f &&
                fabsf(g->py - b->y) < b->h + 60.0f) {
                float cxb = b->init_x + want;
                float lim = b->w * 0.5f;
                if (lim > 0.0f) {
                    if (g->px > cxb + lim) g->px = cxb + lim;
                    if (g->px < cxb - lim) g->px = cxb - lim;
                }
            }
            for (k = 0; k < lv->body_count; k++) {
                Rb4Body *o = &lv->bodies[k];
                if (o == b) continue;
                if ((is_basket && (strcmp(o->name, "wheelPlane") == 0 ||
                                   strncmp(o->name, "wheel", 5) == 0)) ||
                    (!is_basket && strncmp(o->name, "gear", 4) == 0 &&
                     strcmp(o->name, "gearPlane1") != 0 &&
                     strcmp(o->name, "gearPlane2") != 0 &&
                     strcmp(o->name, "gearPlane3") != 0 &&
                     strcmp(o->name, "gearPlane4") != 0) ||
                    (is_scaffold && strncmp(o->name, "wheel", 5) == 0)) {
                    if (is_scaffold) {
                        float piv_x = b->init_x + want +
                            (35.3f + b->w - 36.7f) * 0.5f;
                        float piv_y = b->init_y + 165.0f + b->t;
                        float rad = b->angle * (float)M_PI / 180.0f;
                        float cs = cosf(rad), sn = sinf(rad);
                        float ox = o->init_x - (b->init_x +
                            (35.3f + b->w - 36.7f) * 0.5f);
                        float oy = o->init_y - (b->init_y + 165.0f);
                        o->x = piv_x + ox * cs - oy * sn;
                        o->y = piv_y + ox * sn + oy * cs;
                    } else {
                        o->x = o->init_x + want;
                        o->y = o->init_y +
                               (is_basket ? basket_dy(want) : 0.0f);
                    }
                    o->vx = b->vx; o->vy = b->vy; /* v166 */
                    /* v234 (varredura): cesta parada tinha vx
                     * fantasma de ~0,23 px/s (clamp want>=0
                     * sobre dx=-0,004 das juntas) e as rodas
                     * giravam -0,64 grau/s paradas. Deadband
                     * de 1 px/s: curso real e 95-230 px/s.
                     * As wheel1 das fases 38/40/41 NAO sao
                     * veiculo parado: tem motor revolute nos
                     * dados (0,5/0,5/0,75 rad/s) e giram por
                     * desenho (40: presser liga/desliga). */
                    if (o->kind == RB4_BODY_WHEEL &&
                        fabsf(b->vx) > 1.0f)
                        o->angle += b->vx * dt * 2.2f;
                }
            }
            scripted = 1;
        } else if (body_has_gear(g, i) &&
                   fabsf(b->w - b->h) < 20.0f &&
                   b->dynamic == 2) {
            /* v192 (Lucas img7 fase 9): manivela da gear.
             * Jogador a direita da cruz empurrando p/ esquerda
             * gira a cruz (-70 graus/s; rampa cheia -400 em
             * ~5,7 s) e a gear posicional inclina o jumpPlane
             * (theta/20). Sem empurrar, segura o angulo.
             * Jogador nao atravessa p/ cima da cruz. */
            int na_zona = g->grounded &&
                g->px > b->x + 10.0f && g->px < b->x + 165.0f &&
                g->py > b->y - 95.0f && g->py < b->y + 15.0f;
            b->x = b->init_x; b->y = b->init_y;
            b->vx = b->vy = 0.0f;
            if (na_zona && g->input_axis < -0.3f) {
                b->angle -= 70.0f * dt;
                if (b->angle < -401.0f) b->angle = -401.0f;
                if (g->px < b->x + 40.0f) g->px = b->x + 40.0f;
                if (g->vx < -60.0f) g->vx = -60.0f;
            } else if (na_zona && g->input_axis > 0.3f &&
                       b->angle < 0.0f) {
                b->angle += 70.0f * dt;
                if (b->angle > 0.0f) b->angle = 0.0f;
            }
            scripted = 2; /* mantem angulo (abaixo) */
        } else if (strcmp(b->name, "lift") == 0 && pj &&
            fabsf(pj->axis_y) > 0.5f) {
            /* v102 fase 6: engrenagem sobe a cremalheira da
             * parede e leva a prancha (video m1 ~3:25-3:35).
             * Velocidade tangencial motor 5 rad/s x raio 20 =
             * 100 px/s; curso do chao ao topo do barranco. */
            float top = b->init_y - 270.0f;
            float bot = b->init_y + 120.0f;
            Rb4Joint *rj = body_joint(g, i, RB4_JOINT_REVOLUTE);
            if (b->cycle_dir == 0) b->cycle_dir = -1;
            b->y += 100.0f * (float)b->cycle_dir * dt;
            if (b->y <= top) { b->y = top; b->cycle_dir = 1; }
            if (b->y >= bot) { b->y = bot; b->cycle_dir = -1; }
            b->x = b->init_x;
            b->vx = 0.0f;
            b->vy = 100.0f * (float)b->cycle_dir;
            if (rj) {
                int oi = rj->a == i ? rj->b : rj->a;
                if (oi >= 0 && oi < lv->body_count)
                    lv->bodies[oi].y = b->y;
            }
            scripted = 1;
        } else if (b->kind == RB4_BODY_BUTTON) {
            float travel = 42.0f, off, ex = 1.0f, ey = 0.0f, el;
            float spd = 300.0f;
            if (pj) {
                ex = pj->axis_x; ey = pj->axis_y;
                el = sqrtf(ex * ex + ey * ey);
                if (el > 0.001f) { ex /= el; ey /= el; }
                if (pj->has_limits)
                    travel = fabsf(pj->limit_b - pj->limit_a);
                if (fabsf(pj->motor_speed) > 1.0f)
                    /* v170: velocidade do XML (x45 ja no JSON);
                     * o *2.2f fazia o botao afundar a 297/99
                     * px/s em vez de 135/45. */
                    spd = fabsf(pj->motor_speed);
            }
            if (b->system == 2) {
                /* Presser de chao: afunda ao pisar. */
                off = b->pressed ? travel : 0.0f;
                if (fabsf(ey) < fabsf(ex)) { ex = 0.0f; ey = 1.0f; }
            } else {
                /* Button de parede: empurra para dentro
                 * (-orient no eixo; limites da junta conferem). */
                float dir = b->orient < 0.0f ? 1.0f : -1.0f;
                off = b->pressed ? dir * travel : 0.0f;
                if (fabsf(ey) > fabsf(ex))
                    off = b->pressed ? travel : 0.0f;
            }
            move_toward(b, b->init_x + ex * off, b->init_y + ey * off,
                        spd, dt);
            scripted = 1;
        } else if (b->kind == RB4_BODY_DOOR && (b->flag & 4)) {
            float travel = 190.0f, off, ex = 0.0f, ey = 1.0f, el;
            float spd = 210.0f;
            if (pj) {
                ex = pj->axis_x; ey = pj->axis_y;
                el = sqrtf(ex * ex + ey * ey);
                if (el > 0.001f) { ex /= el; ey /= el; }
                if (pj->has_limits)
                    travel = fabsf(pj->limit_b - pj->limit_a);
                if (fabsf(pj->motor_speed) > 1.0f)
                    spd = fabsf(pj->motor_speed);
                if (spd < 40.0f) spd = 40.0f;
            }
            off = b->state ? -travel : 0.0f;
            /* v104: nao fechar sobre o jogador no vao (ejetava
             * para baixo do chao na fase 23). */
            if (!b->state &&
                fabsf(g->px - b->init_x) < b->w * 0.5f + lv->player_radius &&
                fabsf(g->py - b->init_y) < b->h * 0.5f + lv->player_radius)
                off = b->y - b->init_y;
            move_toward(b, b->init_x + ex * off, b->init_y + ey * off,
                        spd, dt);
            scripted = 1;
        } else if ((b->flag & 16) &&
                   (b->kind == RB4_BODY_HAMMER || b->kind == 0) &&
                   strncmp(b->name, "hamPatch", 8) != 0) {
            /* v106: hamPatch e cobertura estatica invisivel do
             * XML; nao desce dessincronizado nem faz som. */
            float top = b->param1, bot = b->param2;
            float period = b->param3 > 0.4f ? b->param3 : 2.4f;
            float f, ty;
            int on = hammer_on(g, b);
            /* v206: prensas do chefe 45 seguem a agenda do
             * video (ondas/padroes), nao o ciclo generico. */
            float ty45 = boss45_press_y(g, b, top, bot);
            /* v75: prensa do chefe espera a intro (spawn seguro
             * na fase 45, jogador nasce sob as prensas). */
            if (on && g->boss_intro_t <= 0) b->cycle_t += dt;
            f = (b->cycle_t + b->param4) / period;
            f -= floorf(f);
            if (ty45 > -1e8f) ty = ty45;
            else if (!on) ty = top;
            else if (b->control) {
                /* v98: ciclo medido no video da 45 (periodo 8 s:
                 * topo 3,5 descida 0,5 fundo 0,5 subida 1,5). */
                if (f < 0.44f) ty = top;
                else if (f < 0.50f)
                    ty = top + (bot - top) * ((f - 0.44f) / 0.06f);
                else if (f < 0.56f) ty = bot;
                else if (f < 0.75f)
                    ty = bot - (bot - top) * ((f - 0.56f) / 0.19f);
                else ty = top;
            }
            else if (f < 0.35f) ty = top;
            else if (f < 0.50f)
                ty = top + (bot - top) * ((f - 0.35f) / 0.15f);
            else if (f < 0.70f) ty = bot;
            else ty = bot - (bot - top) * ((f - 0.70f) / 0.30f);
            /* v102: sem pop no 1o frame/respawn: passo limitado
             * a velocidade do ciclo ate alcancar ty. v131:
             * prensas 37/42 nascem fora da trajetoria do ciclo
             * (JSON y fora de [top,bot]) e deslizavam visivel a
             * cada respawn; no 1o passo do ciclo assenta direto
             * na posicao do ciclo. */
            if (b->cycle_t > dt * 1.01f) {
                float max_step = fabsf(bot - top) /
                                 ((b->control ? 0.06f : 0.15f) *
                                  period) * dt;
                if (ty > b->y + max_step) ty = b->y + max_step;
                if (ty < b->y - max_step) ty = b->y - max_step;
            }
            b->vy = (ty - b->y) / dt;
            b->vx = 0.0f;
            b->x = b->init_x;
            /* v100: som da prensa ao chegar no fundo (press.ogg),
             * so perto do jogador p/ nao roubar vozes. */
            if (on && ty >= bot - 1.0f && !b->state &&
                sfx_visivel(g, b->x, b->y))
                g->audio_events |= RB4_SFX_PRESS;
            b->state = (on && ty >= bot - 1.0f) ? 1 : 0;
            b->y = ty;
            scripted = 1;
        } else if (b->flag & 8) {
            /* Lift/plank: axis 0 = limites em X, 1 = em Y.
             * So anda ligado (presser) ou auto; fase inicial
             * e sentido vem de phaseRaw/invert. */
            float lo = b->limit_a_px, hi = b->limit_b_px;
            float spd = b->param3 > 10.0f ? b->param3 : 120.0f;
            float cur = b->axis == 0 ? b->x : b->y;
            int on = lift_on(g, b);
            if (lo > hi) { float t = lo; lo = hi; hi = t; }
            if (b->cycle_dir == 0)
                b->cycle_dir = (b->phase_raw < 0.0f) != (b->invert != 0)
                                   ? -1 : 1;
            if (b->axis == 0 &&
                strncmp(b->name, "plank", 5) == 0) {
                /* v226 (Lucas video v225: "plataformas sem
                 * fisica, parecem um PNG"): a prancha de
                 * correntes invertia a velocidade no mesmo
                 * quadro e nunca inclinava, nem com peso na
                 * ponta. Agora acelera/freia como corpo com
                 * massa (rampa de 300 px/s2 ate a velocidade
                 * dos dados) e bascula: contra o movimento
                 * nas reversoes e p/ o lado do peso (jogador
                 * ou inimigo sobre ela), com mola de retorno.
                 * Curso, limites e velocidade de cruzeiro
                 * dos dados intocados. */
                float alvo_v = (on && hi - lo > 1.0f)
                    ? spd * (float)b->cycle_dir : 0.0f;
                float load_dx = 0.0f, alvo_a;
                int ei;
                /* velocidade da rampa em cycle_t: o solver
                 * de juntas reescreve b->vx (media com os
                 * elos) e a rampa oscilava 5..130 px/s. */
                if (fabsf(b->cycle_t) > spd + 1.0f)
                    b->cycle_t = 0.0f;
                if (b->cycle_t < alvo_v) {
                    b->cycle_t += 300.0f * dt;
                    if (b->cycle_t > alvo_v) b->cycle_t = alvo_v;
                } else if (b->cycle_t > alvo_v) {
                    b->cycle_t -= 300.0f * dt;
                    if (b->cycle_t < alvo_v) b->cycle_t = alvo_v;
                }
                b->vx = b->cycle_t;
                cur = b->x + b->vx * dt;
                if (cur >= hi) { cur = hi; b->cycle_dir = -1; }
                if (cur <= lo) { cur = lo; b->cycle_dir = 1; }
                if (fabsf(g->px - cur) < b->w * 0.5f + 10.0f &&
                    fabsf((g->py + lv->player_radius) -
                          (b->y - b->h * 0.5f)) < 36.0f)
                    load_dx = g->px - cur;
                for (ei = 0; ei < lv->enemy_count; ei++) {
                    Rb4Enemy *e = &lv->enemies[ei];
                    if (e->alive &&
                        fabsf(e->x - cur) < b->w * 0.5f + 6.0f &&
                        fabsf((e->y + e->h * 0.5f) -
                              (b->y - b->h * 0.5f)) < 42.0f)
                        load_dx += e->x - cur;
                }
                alvo_a = -b->vx * 0.012f + load_dx * 0.03f;
                if (alvo_a > 4.0f) alvo_a = 4.0f;
                if (alvo_a < -4.0f) alvo_a = -4.0f;
                b->ang_vel = (alvo_a - b->angle) * 4.0f;
                b->angle += b->ang_vel * dt;
                b->vy = 0.0f;
                b->x = cur;
                b->y = b->init_y + fabsf(b->angle) * 0.25f;
            } else if (on && hi - lo > 1.0f) {
                cur += spd * (float)b->cycle_dir * dt;
                if (cur >= hi) { cur = hi; b->cycle_dir = -1; }
                if (cur <= lo) { cur = lo; b->cycle_dir = 1; }
                if (b->axis == 0) {
                    b->vx = (cur - b->x) / dt; b->vy = 0.0f;
                    b->x = cur; b->y = b->init_y;
                } else {
                    b->vy = (cur - b->y) / dt; b->vx = 0.0f;
                    b->y = cur; b->x = b->init_x;
                }
            } else if (b->axis == 0) {
                b->vx = (cur - b->x) / dt; b->vy = 0.0f;
                b->x = cur; b->y = b->init_y;
            } else {
                b->vy = (cur - b->y) / dt; b->vx = 0.0f;
                b->y = cur; b->x = b->init_x;
            }
            scripted = 1;
        } else if (b->no_draw && pj && pj->has_motor &&
                   fabsf(pj->axis_x) > 0.5f) {
            /* v103: ancora da corrente dos lifts 38/39/41 segue
             * a prancha no trilho (antes andava em Y a 2,25px/s
             * e a corrente desabava/esticava). */
            int k; float off = 0.0f;
            for (k = 0; k < lv->body_count; k++) {
                Rb4Body *o = &lv->bodies[k];
                if ((o->flag & 8) &&
                    fabsf(o->init_x - b->init_x) < 2.0f)
                    off = o->x - o->init_x;
            }
            b->vx = dt > 0.0f ? (b->init_x + off - b->x) / dt : 0.0f;
            b->vy = 0.0f;
            b->x = b->init_x + off;
            b->y = b->init_y;
            scripted = 1;
        } else if (pj && pj->has_motor && body_movable(b) &&
                   b->kind != RB4_BODY_DOOR) {
            /* hide/move/plat com motor prismatico. */
            float ex = pj->axis_x, ey = pj->axis_y;
            float el = sqrtf(ex * ex + ey * ey);
            float spd = fabsf(pj->motor_speed);
            int is_hide = b->param2 > 20.0f && b->orient != 0.0f &&
                          (b->system == 1 || b->system == 3 ||
                           b->auto_cycle);
            if (el > 0.001f) { ex /= el; ey /= el; }
            if (spd < 1.0f) spd = 110.0f;
            if (spd > 680.0f) spd = 680.0f;
            if (is_hide) {
                /* Estendido = init + orient*viagem; retraido =
                 * init. Com botao, espera o botao; auto cicla
                 * com pausa (delay) nas pontas. */
                float travel = b->param2;
                float target, cur;
                int active = button_target_active(g, b);
                if (b->auto_cycle || b->system == 3) {
                    /* v147: limitA>limitB (hide2 da 29, hide2 da
                     * 19, hide1/3 da 21) nasce estendido: o
                     * intervalo e [-travel,0] a partir do init
                     * e o ciclo comeca retraindo, em fases
                     * opostas ao vizinho limitA=0. Antes
                     * estendia mais travel alem do original. */
                    float lo = 0.0f, hi = travel;
                    if (b->limit_a_px > b->limit_b_px) {
                        lo = -travel; hi = 0.0f;
                    }
                    if (b->t > 0.0f) {
                        b->t -= dt;
                        target = b->move_pos;
                    } else {
                        if (b->cycle_dir == 0)
                            b->cycle_dir = lo < 0.0f ? -1 : 1;
                        target = b->cycle_dir > 0 ? hi : lo;
                        if (fabsf(b->move_pos - target) < 1.0f) {
                            b->cycle_dir = -b->cycle_dir;
                            b->t = b->delay > 0.0f ? b->delay : 0.6f;
                        }
                    }
                } else {
                    target = active ? travel : 0.0f;
                }
                cur = b->move_pos;
                if (cur < target) {
                    cur += spd * dt;
                    if (cur > target) cur = target;
                } else if (cur > target) {
                    cur -= spd * dt;
                    if (cur < target) cur = target;
                }
                /* v104: som de corrente ao comecar a deslizar.
                 * v110: so na transicao parado->movendo; a
                 * condicao antiga (vx<1) era verdadeira todo
                 * frame nas hide 19/20 (vx volta a 0 entre
                 * frames): 2880 eventos/60s no spawn da 20. */
                /* v111: gate pelo retangulo visivel (o de
                 * 1250x800 deixava hide fora da tela soar:
                 * 18 CHAIN/30 s na 25, 24/60 s na 27). */
                if (cur != b->move_pos && !b->chain_moving &&
                    sfx_visivel(g, b->x, b->y))
                    g->audio_events |= RB4_SFX_CHAIN;
                b->chain_moving = cur != b->move_pos;
                b->vx = (b->orient * (cur - b->move_pos)) / dt;
                b->vy = 0.0f;
                b->move_pos = cur;
                b->x = b->init_x + b->orient * cur;
                b->y = b->init_y;
            } else {
                /* move/plat: ping-pong entre limites absolutos
                 * no eixo; com botao, so anda acionado. */
                float lo, hi, cur;
                int active = button_target_active(g, b);
                if (fabsf(b->limit_b_px - b->limit_a_px) > 1.0f) {
                    lo = b->limit_a_px; hi = b->limit_b_px;
                } else if (pj->has_limits) {
                    float base = b->axis == 0 ? b->init_x : b->init_y;
                    lo = base + (pj->limit_a < pj->limit_b
                                     ? pj->limit_a : pj->limit_b);
                    hi = base + (pj->limit_a > pj->limit_b
                                     ? pj->limit_a : pj->limit_b);
                } else {
                    float base = b->axis == 0 ? b->init_x : b->init_y;
                    lo = base - 150.0f; hi = base + 150.0f;
                }
                if (lo > hi) { float t = lo; lo = hi; hi = t; }
                cur = b->axis == 0 ? b->x : b->y;
                if (b->cycle_dir == 0)
                    b->cycle_dir = pj->motor_speed < 0.0f ? -1 : 1;
                if (active && hi - lo > 1.0f) {
                    if (b->t > 0.0f) b->t -= dt;
                    else {
                        cur += spd * (float)b->cycle_dir * dt;
                        if (cur >= hi) {
                            cur = hi; b->cycle_dir = -1;
                            if (b->delay > 0.0f) b->t = b->delay;
                        }
                        if (cur <= lo) {
                            cur = lo; b->cycle_dir = 1;
                            if (b->delay > 0.0f) b->t = b->delay;
                        }
                    }
                }
                if (b->axis == 0) {
                    b->vx = (cur - b->x) / dt; b->vy = 0.0f;
                    b->x = cur; b->y = b->init_y;
                } else {
                    b->vy = (cur - b->y) / dt; b->vx = 0.0f;
                    b->y = cur; b->x = b->init_x;
                }
            }
            scripted = 1;
        }
        if (scripted) {
            /* v191: andaime mantem o angulo da pista.
             * v192: manivela (scripted=2) mantem o giro. */
            /* v226: prancha automatica de correntes mantem
             * a bascula da mola acima (antes o reset aqui
             * apagava o angulo todo quadro: PNG rigido). */
            if (scripted != 2 &&
                !(strcmp(b->name, "plane1") == 0 &&
                  b->w > 120.0f && lv->id <= 15) &&
                !((b->flag & 8) && b->axis == 0 &&
                  strncmp(b->name, "plank", 5) == 0))
                b->angle = b->init_angle;
            if (!((b->flag & 8) && b->axis == 0 &&
                  strncmp(b->name, "plank", 5) == 0))
                b->ang_vel = 0.0f;
            b->grounded = 1; /* nao integra no subpasso dinamico */
        }
    }

    /* v105: cargo dorme ate o jogador encostar (66: rolava
     * sozinho ladeira abaixo e levava o jogador idle ate a
     * porta sem a chave; 64 derivava sem parar). Rodas do
     * andaime roteirizado (4/12) tambem nao integram: giravam
     * 97 graus/s paradas. */
    {
        int cargo_awake = 0, has_scaffold = 0, jumper_awake = 0;
        for (i = 0; i < lv->body_count; i++) {
            Rb4Body *b = &lv->bodies[i];
            if (strncmp(b->name, "cargo", 5) == 0) {
                int perto =
                    (fabsf(g->px - b->x) <
                         b->w * 0.5f + lv->player_radius + 36.0f &&
                     fabsf(g->py - b->y) <
                         b->h * 0.5f + lv->player_radius + 36.0f);
                /* v178 (frente B 6/A 3): cargo assentado e
                 * longe volta a dormir (antes state=1 era
                 * para sempre: o da 13 derivava sozinho
                 * -18 px em 8 s com o jogador longe, e o
                 * solto rolava ate sair do alcance). Rolando
                 * de verdade (|vx|>=15) continua acordado. */
                if (!perto && fabsf(b->vx) < 15.0f &&
                    fabsf(b->vy) < 60.0f &&
                    !(lv->id == 66 && g->px >= b->x - 40.0f))
                    b->state = 0;
                if (b->state ||
                    /* v106: 66 cargo persegue desde o inicio */
                    (lv->id == 66 && g->px >= b->x - 40.0f) ||
                    perto) {
                    b->state = 1;
                    cargo_awake = 1;
                }
            }
            /* v167 (fase 14): jumper dorme ate o jogador
             * chegar (padrao cargo). Acordado no idle, o
             * carrinho andava sozinho sobre as rodas (creep),
             * caia da fase em ~42 s e caia para sempre. */
            if (strcmp(b->name, "jumper") == 0 &&
                (b->state ||
                 (fabsf(g->px - b->x) < 300.0f &&
                  fabsf(g->py - b->y) < 260.0f))) {
                b->state = 1;
                jumper_awake = 1;
            }
            if (strcmp(b->name, "plane1") == 0 && b->w > 120.0f &&
              b->h > 120.0f &&
                lv->id <= 15)
                has_scaffold = 1;
        }
        for (i = 0; i < lv->body_count; i++) {
            Rb4Body *b = &lv->bodies[i];
            lv->body_sleep[i] = 0;
            if (!jumper_awake &&
                strcmp(b->name, "jumper") == 0)
                lv->body_sleep[i] = 1;
            if (!cargo_awake &&
                (strncmp(b->name, "cargo", 5) == 0 ||
                 (strncmp(b->name, "wheel", 5) == 0 &&
                  body_joint(g, i, RB4_JOINT_REVOLUTE) &&
                  lv->id >= 61)))
                lv->body_sleep[i] = 1;
            if (has_scaffold &&
                (strncmp(b->name, "wheel", 5) == 0 ||
                 strcmp(b->name, "plane1") == 0))
                lv->body_sleep[i] = 1; /* roteirizado, sem integrar */
            /* v178: kind1 nao-cargo (box1 da 13, key) assentado
             * e longe dorme igual ao cargo (deriva sozinho);
             * perto do jogador acorda no quadro seguinte. */
            if (b->kind == RB4_BODY_CRATE &&
                strncmp(b->name, "cargo", 5) != 0 &&
                fabsf(b->vx) < 15.0f && fabsf(b->vy) < 60.0f &&
                !(fabsf(g->px - b->x) <
                      b->w * 0.5f + lv->player_radius + 36.0f &&
                  fabsf(g->py - b->y) <
                      b->h * 0.5f + lv->player_radius + 36.0f))
                lv->body_sleep[i] = 1;
        }
        /* v178: corpo empurravel dormindo nao guarda vx
         * fantasma (cargo da 69 vx=-47 parado). */
        for (i = 0; i < lv->body_count; i++) {
            Rb4Body *b = &lv->bodies[i];
            if (lv->body_sleep[i] &&
                (body_pushable(b) ||
                 b->kind == RB4_BODY_WHEEL) &&
                strcmp(b->name, "plane1") != 0) {
                b->vx = 0.0f; b->vy = 0.0f;
            }
        }
        /* v106: sleep propaga pelas juntas (69: sensor soldado
         * ao cargo caia 323 mil px e arrastava o cargo). */
        {
            int changed = 1, guard = 0;
            while (changed && guard++ < RB4_MAX_BODIES) {
                changed = 0;
                for (i = 0; i < lv->joint_count; i++) {
                    Rb4Joint *jt = &lv->joints[i];
                    if (jt->a >= 0 && jt->b >= 0 &&
                        lv->body_sleep[jt->a] != lv->body_sleep[jt->b]) {
                        lv->body_sleep[jt->a] = lv->body_sleep[jt->b] = 1;
                        changed = 1;
                    }
                }
            }
        }
    }
    /* ---- corpos dinamicos: 2 subpassos + juntas ---- */
    for (sub = 0; sub < 2; sub++) {
        float sdt = dt * 0.5f;
        float sub_x[RB4_MAX_BODIES], sub_y[RB4_MAX_BODIES];
        float sub_ang[RB4_MAX_BODIES];
        for (i = 0; i < lv->body_count; i++) {
            sub_x[i] = lv->bodies[i].x;
            sub_y[i] = lv->bodies[i].y;
            sub_ang[i] = lv->bodies[i].angle;
        }
        for (i = 0; i < lv->body_count; i++) {
            Rb4Body *b = &lv->bodies[i];
            Rb4Joint *rj;
            if (lv->body_sleep[i]) continue; /* v105 */
            if (b->dynamic != 2) continue;
            if (b->kind == RB4_BODY_BUTTON ||
                (b->kind == RB4_BODY_DOOR && (b->flag & 4)) ||
                (b->flag & 16) || (b->flag & 8) ||
                strcmp(b->name, "lift") == 0)
                continue;
            rj = body_joint_motor(g, i, RB4_JOINT_REVOLUTE);
            if (!rj) rj = body_joint(g, i, RB4_JOINT_REVOLUTE);
            if (rj && rj->has_motor &&
                (b->kind == RB4_BODY_WHEEL || b->sensor ||
                 b->cat == 0 ||
                 /* v102: lift 6/paddle 8/waterMill 10 sao kind 0
                  * cat 1 com motor revolute ancorado: giravam
                  * nunca. Centro fixo, so o angulo avanca. */
                 (b->kind == 0 && (rj->a < 0 || rj->b < 0)))) {
                /* v75 fase 40: presser liga/desliga o motor. */
                if (b->button_id > 0 &&
                    !presser_target_on(g, b->on_by_default, 7, i,
                                       -1, -1))
                    b->ang_vel = 0.0f;
                else
                    b->ang_vel = rj->motor_speed * 57.2958f;
                b->angle += b->ang_vel * sdt;
                if (b->angle > 360.0f) b->angle -= 360.0f;
                if (b->angle < -360.0f) b->angle += 360.0f;
                continue;
            }
            if (body_joint(g, i, RB4_JOINT_PRISMATIC) &&
                body_joint(g, i, RB4_JOINT_PRISMATIC)->has_motor)
                continue; /* roteirizado acima */
            /* v82: roda/engrenagem sensor e pivo fixo (fase 10:
             * sem motor, a gravidade arrastava as rodas e o
             * wheelPlane junto). */
            if (b->sensor && b->kind == RB4_BODY_WHEEL) continue;
            /* v164: torque da gravidade em torno da dobradica
             * (centroide fora da ancora) e tombo de corpo alto
             * livre ja inclinado. alpha = g * r_x / (I/m), com
             * r = centroide-ancora girado; I/m aprox. r^2 +
             * (w^2+h^2)/12. O contato de repouso (abaixo, apos
             * as juntas) segura quem esta apoiado. */
            {
                float alx, aly, clx, cly;
                /* v193: martelo/alavanca armados sem torque
                 * gravitacional ate disparar (idle nao cai). */
                /* so o martelo: torque da alavanca fica (empurrar
                 * igual v192); deriva do idle e segurada pelo
                 * assentamento abaixo quando o jogador esta longe. */
                int armado = lever_hammer_body(g) &&
                             !lever_hammer_triggered(g) &&
                             (b->kind == RB4_BODY_HAMMER ||
                              (strcmp(b->name, "wood2") == 0 &&
                               (fabsf(g->px - b->x) > 260.0f ||
                                fabsf(g->py - b->y) > 260.0f)));
                if (!armado &&
                    body_gravity_torque(g, i, b, &alx, &aly,
                                        &clx, &cly)) {
                    float rad = b->angle * (float)M_PI / 180.0f;
                    float cs = cosf(rad), sn = sinf(rad);
                    float rx = (clx - alx) * cs - (cly - aly) * sn;
                    float r2 = (clx - alx) * (clx - alx) +
                               (cly - aly) * (cly - aly);
                    float inertia = r2 + (b->w * b->w + b->h * b->h) / 12.0f;
                    /* v183: viga mais leve com o jogador
                     * embaixo empurrando (metade do torque).
                     * v184 (Lucas: caida artificial e
                     * "pesada"): viga longa com dobradica
                     * (w > 2h, ancora na ponta) cai com 0,45x
                     * do torque e teto de 75 graus/s -- a
                     * aceleracao continua progressiva, sem o
                     * chicote de ~125 graus/s no fim; o
                     * congelamento inicial e tratado no
                     * clamp de repouso (acompanhar o suporte
                     * que tomba). */
                    if (inertia > 1.0f) {
                        int hld = hinge_lift_dir(g, i, b);
                        float tf = (hld == 1 || hld == -1 ||
                                    (hld != 0 &&
                                     fabsf(g->input_axis) <= 0.65f))
                                   ? 0.5f
                                   : (b->w > b->h * 2.0f
                                      ? 0.45f
                                      : 1.0f);
                        b->ang_vel += g->gravity_dir * lv->gravity *
                                      tf * rx / inertia *
                                      57.2958f * sdt;
                        if (b->w > b->h * 2.0f) {
                            float cap = lv->id == 2 ? 70.0f : 75.0f;
                            if (b->ang_vel > cap) b->ang_vel = cap;
                            if (b->ang_vel < -cap) b->ang_vel = -cap;
                        }
                    }
                } else if (!body_torque_excluded(b) &&
                           !body_has_joint(g, i) && b->grounded) {
                    float hw, hh, dev;
                    body_local_half(b, &hw, &hh);
                    dev = b->angle - b->init_angle;
                    while (dev > 180.0f) dev -= 360.0f;
                    while (dev < -180.0f) dev += 360.0f;
                    /* v176 (Lucas: queda da viga artificial):
                     * o tombo gravitacional e o de um corpo
                     * apoiado na quina da base: so acelera
                     * depois do angulo de equilibrio
                     * atan(hw/hh) (poste fase 2: ~3,9 graus);
                     * antes disso a gravidade restaura, como
                     * no fisico original -- empurrao curto nao
                     * derruba sozinho, empurrao sustentado
                     * passa do equilibrio e a queda acelera
                     * de verdade (sem o amortecimento viscoso
                     * que segurava o tombo em camera lenta,
                     * ver atrito angular abaixo). */
                    if (hh > hw * 1.5f && hh > 20.0f &&
                        fabsf(dev) > 0.5f && fabsf(dev) < 140.0f) {
                        float eq = atan2f(hw, hh) * 57.2958f;
                        if (lv->id == 2 &&
                            strcmp(b->name, "wood2") == 0)
                            eq = 3.0f; /* v185 poste leve */
                        /* passado de deitado (>80), a gravidade
                         * assenta o corpo plano (90) em vez de
                         * deixa-lo escorado atravessado onde o
                         * impacto parou (poste a 112 graus
                         * fechava o pe da rampa e prendia quem
                         * chegava depois da queda). */
                        float eff = fabsf(dev) < 80.0f
                            ? dev - (dev > 0.0f ? eq : -eq)
                            : (dev > 0.0f ? 90.0f : -90.0f) - dev;
                        b->ang_vel += g->gravity_dir * lv->gravity /
                                      hh * sinf(eff * (float)M_PI / 180.0f) *
                                      57.2958f * sdt;
                    }
                }
            }
            /* v193: alavanca wood2 assenta no idle (deriva
             * -11,7 -> -29 graus e ang_vel sem teto -2226/s):
             * teto 110 graus/s sempre; longe do jogador e sem
             * disparar, amortecimento + mola fraca p/ o angulo
             * inicial. Empurrando/perto, nada muda. */
            if (strcmp(b->name, "wood2") == 0 &&
                lever_hammer_body(g)) {
                /* teto 110 no idle/armado; disparado/empurrando
                 * a alavanca precisa girar de verdade p/ o
                 * jogador passar (v192 chegava a ~1800 graus/s
                 * no empurrao; teto 600 mantem a passagem sem o
                 * absurdo do idle). */
                float avcap = lever_hammer_triggered(g)
                                  ? 600.0f : 110.0f;
                if (b->ang_vel > avcap) b->ang_vel = avcap;
                if (b->ang_vel < -avcap) b->ang_vel = -avcap;
                if (!lever_hammer_triggered(g) &&
                    (fabsf(g->px - b->x) > 260.0f ||
                     fabsf(g->py - b->y) > 260.0f)) {
                    float dev = b->init_angle - b->angle;
                    while (dev > 180.0f) dev -= 360.0f;
                    while (dev < -180.0f) dev += 360.0f;
                    b->ang_vel *= 1.0f - 4.0f * sdt;
                    b->ang_vel += dev * 3.0f * sdt;
                    if (fabsf(dev) < 0.05f &&
                        fabsf(b->ang_vel) < 0.5f)
                        b->ang_vel = 0.0f;
                }
            }
            /* v176 frente D (Lucas fase 4: caixa na
             * plataforma flutuando e nao cai): corpo largo
             * livre apoiado so numa ponta tomba p/ o lado
             * sem apoio. A prancha da mesinha (wood1) ficava
             * horizontal no ar, apoiada na saliencia do
             * penhasco, depois de derrubar o poste (wood2):
             * gravidade linear no centro nao gera torque e
             * o contato da ponta zerava vy. Com apoio alem
             * do centro (poste em pe) nao tomba. */
            if (!body_torque_excluded(b) &&
                !body_has_joint(g, i) && b->grounded &&
                b->radius <= 0.0f) {
                float hw, hh, dev;
                body_local_half(b, &hw, &hh);
                dev = b->angle - b->init_angle;
                while (dev > 180.0f) dev -= 360.0f;
                while (dev < -180.0f) dev += 360.0f;
                if (hw > hh * 2.0f && hw > 40.0f &&
                    fabsf(dev) < 55.0f) {
                    float mnx = 1e18f, mxx = -1e18f;
                    float mxy = -1e18f * g->gravity_dir;
                    int pi, np = body_poly_total(g, b);
                    for (pi = 0; pi < np; pi++) {
                        int nv, j;
                        const float (*v)[2] =
                            body_poly_verts(g, b, pi, &nv);
                        for (j = 0; j < nv; j++) {
                            float vx, vy;
                            poly_world_vert(b, v, j, &vx, &vy);
                            if (vx < mnx) mnx = vx;
                            if (vx > mxx) mxx = vx;
                            if ((vy - mxy) * g->gravity_dir > 0.0f)
                                mxy = vy;
                        }
                    }
                    if (mxx > mnx) {
                        /* intervalo de apoio x centro: apoio
                         * so de um lado do centro tomba p/ o
                         * outro (poste em pe apoia alem do
                         * centro da prancha: nao tomba idle) */
                        float sup_mn = 1e18f, sup_mx = -1e18f;
                        float cx = (mnx + mxx) * 0.5f, sx2;
                        float dir = 0.0f;
                        for (sx2 = mnx + 4.0f; sx2 <= mxx - 2.0f;
                             sx2 += 8.0f) {
                            /* base real neste x (borda inferior
                             * do poligono): amostrar tudo no
                             * ponto mais baixo inventava apoio
                             * p/ prancha inclinada apoiada so
                             * na ponta de baixo */
                            float by = -1e18f * g->gravity_dir;
                            int pi2, np2 = body_poly_total(g, b);
                            for (pi2 = 0; pi2 < np2; pi2++) {
                                int nv2, j2;
                                const float (*v2)[2] =
                                    body_poly_verts(g, b, pi2,
                                                    &nv2);
                                for (j2 = 0; j2 < nv2; j2++) {
                                    float ax, ay, bx2, by2, yy;
                                    poly_world_vert(b, v2, j2,
                                                    &ax, &ay);
                                    poly_world_vert(b, v2,
                                        (j2 + 1) % nv2, &bx2, &by2);
                                    if (fabsf(bx2 - ax) < 0.01f)
                                        continue;
                                    if (sx2 < (ax < bx2 ? ax : bx2) ||
                                        sx2 > (ax > bx2 ? ax : bx2))
                                        continue;
                                    yy = ay + (by2 - ay) *
                                         (sx2 - ax) / (bx2 - ax);
                                    if ((yy - by) *
                                        g->gravity_dir > 0.0f)
                                        by = yy;
                                }
                            }
                            if (by * g->gravity_dir < -1e17f)
                                continue;
                            if (!body_support_near(g, b, sx2, by))
                                continue;
                            if (sx2 < sup_mn) sup_mn = sx2;
                            if (sx2 > sup_mx) sup_mx = sx2;
                        }
                        if (sup_mx > sup_mn || sup_mx > -1e17f) {
                            if (sup_mx < cx - 12.0f) dir = 1.0f;
                            else if (sup_mn > cx + 12.0f)
                                dir = -1.0f;
                        }
                        /* v235 (fase 4): prancha diagonal
                         * apoiada dos dois lados do centro
                         * oscilava 24-49 graus sem assentar
                         * (o intervalo de apoio alternava de
                         * lado e cada virada reaplicava o
                         * piso). Apoio abrangendo o centro
                         * com inclinacao grande amortiza e
                         * ela assenta encostada. */
                        if (dir == 0.0f && fabsf(dev) > 20.0f &&
                            !free_bridge_plank(g, i, b)) {
                            if (lv->id == 4 &&
                                strcmp(b->name, "wood1") == 0 &&
                                fabsf(dev) < 48.0f) {
                                /* v236: prancha da mesinha
                                 * assentada inclinada prendia
                                 * o jogador embaixo (perna
                                 * empurrada p/ esquerda, sem
                                 * saida p/ nenhum lado nem
                                 * pulo). Ela continua caindo
                                 * natural ate encostar no
                                 * chao em vez de travar
                                 * inclinada no ar. */
                                float sd = dev > 0.0f ? 1.0f
                                                      : -1.0f;
                                if (sd * b->ang_vel < 30.0f)
                                    b->ang_vel = sd * 30.0f;
                                b->vx += sd * 120.0f * sdt;
                            } else {
                                b->ang_vel *= 1.0f - 6.0f * sdt;
                                b->vx *= 1.0f - 6.0f * sdt;
                            }
                        }
                        if (dir != 0.0f) {
                            /* v235: aceleracao proporcional
                             * ao balanco (ver piso abaixo) */
                            float bal0 = dir > 0.0f
                                ? cx - sup_mx : sup_mn - cx;
                            float bf = bal0 / 25.0f;
                            if (bf < 0.15f) bf = 0.15f;
                            if (bf > 1.0f) bf = 1.0f;
                            b->ang_vel += dir *
                                g->gravity_dir * lv->gravity /
                                hw * 57.2958f *
                                (free_bridge_plank(g, i, b)
                                     ? 0.04f : 0.12f * bf) * sdt;
                            /* atrito de repouso zera ang_vel
                             * < 4 a cada subpasso: sem piso o
                             * tombo andava ~2 graus/s. Piso de
                             * 35 graus/s, teto de 70, e desliza
                             * p/ o lado sem apoio (sair da
                             * saliencia em vez de ser ejetado
                             * p/ dentro do penhasco). */
                            {
                                /* v235 (Lucas fase 4: caixa e
                                 * plataforma "toda bugada"): o
                                 * piso fixo de 35 graus/s fazia
                                 * a prancha da mesinha ficar
                                 * nivelada e imovel enquanto a
                                 * perna andava 65 px, e depois
                                 * girar de repente em velocidade
                                 * constante. Piso proporcional
                                 * ao balanco (centro alem do
                                 * apoio): comeca devagar e
                                 * acelera conforme perde apoio. */
                                float balanco = dir > 0.0f
                                    ? cx - sup_mx
                                    : sup_mn - cx;
                                float piso = free_bridge_plank(g, i, b)
                                    ? 4.0f
                                    : (dir * dev < 25.0f
                                       ? (balanco * 0.8f < 6.0f
                                              ? 6.0f
                                              : balanco * 0.8f > 32.0f
                                                    ? 32.0f
                                                    : balanco * 0.8f)
                                       : 14.0f);
                                if (dir * g->gravity_dir *
                                    b->ang_vel < piso)
                                    b->ang_vel = dir *
                                        g->gravity_dir * piso;
                            }
                            { float teto = free_bridge_plank(g, i, b)
                                               ? 15.0f : 70.0f;
                              if (dir * g->gravity_dir *
                                  b->ang_vel > teto)
                                b->ang_vel = dir *
                                    g->gravity_dir * teto; }
                            if (!free_bridge_plank(g, i, b))
                                b->vx += dir * 90.0f * sdt;
                            if (b->vx > 140.0f) b->vx = 140.0f;
                            if (b->vx < -140.0f) b->vx = -140.0f;
                        }
                    }
                }
            }
            /* v176 frente D: teto angular do corpo alto
             * livre tombando (poste da mesinha fase 4 girava
             * a ~184 graus/s, atravessava o chao e renascia
             * em pe no init, bloqueando a caixa). */
            if (!body_torque_excluded(b) &&
                !body_has_joint(g, i) && b->radius <= 0.0f) {
                float hw4, hh4;
                body_local_half(b, &hw4, &hh4);
                if (hh4 > hw4 * 1.5f && hh4 > 20.0f) {
                    if (b->ang_vel > 110.0f) b->ang_vel = 110.0f;
                    if (b->ang_vel < -110.0f)
                        b->ang_vel = -110.0f;
                }
            }
            /* v75: gravidade cheia, teto = terminal da fase.
             * v191: elo/plataforma larga pendurada por corda
             * e sustentada pela corda -- gravidade cheia fazia
             * a cadeia ceder 28-56 px parada (solver posicional
             * com angulo de corda raso nao vence o peso). Fator
             * 0,12 mantem o desenho; peso do jogador entra pelo
             * carry/torque e a plataforma cede um pouco. */
            {
                float gf = 1.0f;
                if (body_joint(g, i, RB4_JOINT_ROPE) &&
                    (b->kind == RB4_BODY_LINK ||
                     (b->w >= b->h * 2.0f && !b->sensor))) {
                    /* com o jogador em cima, gravidade cheia:
                     * a plataforma cede/balanca como aprovado
                     * (v165); o afundamento era so idle. */
                    gf = player_weight_on_rope(g, b) ? 1.0f : 0.12f;
                    /* v227 (Lucas 2026-12-25 16:34): a
                     * plataforma da fase 7 estava alta, o
                     * elevador da v226 baixou demais; agora
                     * fica em posicao FIXA, 55 px abaixo do
                     * desenho original, sem descer/subir.
                     * Altura medida p/ fechar a rota inteira:
                     * fosso -> pranchinha (y718) -> bridge
                     * -> plato direito (y420), e a rota
                     * normal pelo plato esquerdo. A bascula
                     * de gangorra aprovada continua. */
                    if (lv->id == 7 &&
                        strcmp(b->name, "bridge") == 0) {
                        int ji;
                        b->state = 0;
                        for (ji = 0; ji < lv->joint_count; ji++) {
                            Rb4Joint *jt = &lv->joints[ji];
                            if (jt->type != RB4_JOINT_ROPE)
                                continue;
                            if (jt->a != i && jt->b != i)
                                continue;
                            jt->max_len = 119.0f; /* 64+55 */
                        }
                        gf = 0.0f;
                        b->y = b->init_y + 55.0f;
                        b->vy = 0.0f;
                    } else if (!player_weight_on_rope(g, b))
                        /* mola anti-afundamento p/ a altura do
                         * desenho, so sem o jogador em cima
                         * (com ele, a plataforma cede) */
                        b->vy += ((b->init_y - b->y) * 40.0f -
                                  b->vy * 4.0f) * sdt *
                                 g->gravity_dir;
                }
                b->vy += lv->gravity * gf * g->gravity_dir * sdt;
            }
            if (b->vy > lv->terminal_velocity)
                b->vy = lv->terminal_velocity;
            if (b->vy < -lv->terminal_velocity)
                b->vy = -lv->terminal_velocity;
            /* aDamp/lDamp originais */
            if (b->l_damp > 0.0f) {
                float f = 1.0f - b->l_damp * sdt;
                if (f < 0.0f) f = 0.0f;
                b->vx *= f; b->vy *= f;
            }
            /* v103: beamPlat 28 (corda, larga) com amortecimento
             * extra: oscilava 593px sozinha sem assentar. */
            if (b->w > b->h * 2.0f &&
                body_joint(g, i, RB4_JOINT_ROPE)) {
                float f = 1.0f - 0.8f * sdt;
                b->vx *= f; b->vy *= f;
            }
            if (b->a_damp > 0.0f) {
                float f = 1.0f - b->a_damp * sdt;
                if (f < 0.0f) f = 0.0f;
                b->ang_vel *= f;
            }
            /* v99: teto de vx (carrinho 66 ganhava 900 px/s sozinho) */
            if (b->vx > 650.0f) b->vx = 650.0f;
            if (b->vx < -650.0f) b->vx = -650.0f;
            push_cap(g, b); /* v170/v178: teto de empurrao 150 */
            /* v165: corpo alto deitado empurravel sem disparar
             * atraves do penhasco (poste da fase 2). */
            if (!body_torque_excluded(b) && !body_has_joint(g, i)) {
                float hw3, hh3, dev4;
                body_local_half(b, &hw3, &hh3);
                dev4 = fabsf(b->angle - b->init_angle);
                while (dev4 > 180.0f) dev4 -= 360.0f;
                if (hh3 > hw3 * 1.5f && fabsf(dev4) >= 45.0f) {
                    if (b->vx > 400.0f) b->vx = 400.0f;
                    if (b->vx < -400.0f) b->vx = -400.0f;
                }
            }
            /* v100: cargo nao ganha energia sozinho (64/66). */
            if (strncmp(b->name, "cargo", 5) == 0) {
                if (b->vx > 420.0f) b->vx = 420.0f;
                if (b->vx < -420.0f) b->vx = -420.0f;
                b->vx *= 1.0f - 0.55f * sdt;
                if (b->vy < -420.0f) b->vy = -420.0f;
                if (lv->id == 66) { /* v106 cacamba nao capota */
                    float dd = b->angle - b->init_angle;
                    while (dd > 180.0f) dd -= 360.0f;
                    while (dd < -180.0f) dd += 360.0f;
                    if (dd > 32.0f) { b->angle = b->init_angle + 32.0f; if (b->ang_vel > 0.0f) b->ang_vel = 0.0f; }
                    if (dd < -32.0f) { b->angle = b->init_angle - 32.0f; if (b->ang_vel < 0.0f) b->ang_vel = 0.0f; }
                    b->ang_vel *= 1.0f - 1.2f * sdt;
                }
            }
            /* v109: martelo pendulo da fase 8 nao vira 170
             * graus permanente ao pisar: limite +-60 e mola
             * de retorno ao repouso. */
            if (b->kind == RB4_BODY_HAMMER && !(b->flag & 16)) {
                float dd = b->angle - b->init_angle;
                while (dd > 180.0f) dd -= 360.0f;
                while (dd < -180.0f) dd += 360.0f;
                /* v193: armado fica no angulo inicial ate a
                 * alavanca/jogador disparar. */
                if (!lever_hammer_triggered(g)) {
                    b->angle = b->init_angle;
                    b->ang_vel = 0.0f;
                    dd = 0.0f;
                }
                /* v192 (Lucas img2): sem mola de retorno --
                 * recolhido o braco, o martelo cai pela
                 * gravidade e fica caido. So limites. */
                if (dd > 60.0f) { b->angle = b->init_angle + 60.0f; if (b->ang_vel > 0.0f) b->ang_vel = 0.0f; }
                if (dd < -85.0f) { b->angle = b->init_angle - 85.0f; if (b->ang_vel < 0.0f) b->ang_vel = 0.0f; }
            }
            /* v109: carrinho 66 assenta em baixa velocidade
             * (oscilava empurrando o jogador pela porta). */
            if (lv->id == 66 && strncmp(b->name, "cargo", 5) == 0 &&
                fabsf(b->vx) < 90.0f)
                b->vx *= 1.0f - 2.5f * sdt;
            /* v191 (prancha/cabine de corrente sem balanco,
             * fase 32): pendulo -- mola de retorno ao centro
             * (gravidade/comprimento da corrente) e arco de
             * subida nas pontas. O empurrao do jogador entra
             * no carry abaixo. Sem jogador, assenta no centro. */
            if ((strncmp(b->name, "plank", 5) == 0 ||
                 strncmp(b->name, "cabine", 6) == 0) &&
                body_joint_count(g, i, RB4_JOINT_REVOLUTE) >= 2) {
                float pdx = b->x - b->init_x;
                float arc_y = b->init_y + pdx * pdx / 520.0f;
                b->vx += (-pdx * 3.0f - b->vx * 0.25f) * sdt;
                if (b->vx > 280.0f) b->vx = 280.0f;
                if (b->vx < -280.0f) b->vx = -280.0f;
                b->vy += ((arc_y - b->y) * 18.0f -
                          b->vy * 2.0f) * sdt;
            }
            b->x += b->vx * sdt;
            b->y += b->vy * sdt;
            b->angle += b->ang_vel * sdt;
            b->grounded = 0;
            body_collide_terrain(g, b);
            body_collide_bodies(g, b);
            if (b->grounded) {
                /* v176 (Lucas: queda da viga artificial):
                 * corpo alto livre tombando nao sofre o
                 * sleep/atrito angular generico: o zero
                 * abaixo de 4 graus/s apagava a aceleracao
                 * angular a cada subpasso (o incremento do
                 * torque e menor que isso no inicio do
                 * tombo) e o amortecimento de ~5,7/s punha
                 * um teto viscoso na velocidade -- a queda
                 * aprovada na v164 (jogador correndo atraves)
                 * virou, com o teto anti-prisao da v166,
                 * poste congelado ~1 s, viga parada em
                 * -0,27 grau e chicote no fim. Quem segura o
                 * poste e o equilibrio da base; o atrito
                 * linear da base continua. Corpo com
                 * dobradica mantem sleep/atrito: sem eles a
                 * prancha em pe da fase 8 caia sozinha. */
                int alto = 0;
                float alto_dev = 0.0f;
                /* v98: disco circular rola (atrito de rolamento
                 * menor, angulo acompanha vx) e nao acumula vx. */
                int disco = b->radius > 40.0f && b->kind == 0;
                /* v164: corpo alto livre tombando tem atrito de
                 * base maior (sem isso o poste da fase 2 era
                 * empurrado rolando ate dentro do penhasco). */
                if (!disco && !body_torque_excluded(b) &&
                    !body_has_joint(g, i)) {
                    float hw2, hh2;
                    body_local_half(b, &hw2, &hh2);
                    alto = hh2 > hw2 * 1.5f && hh2 > 20.0f;
                    alto_dev = b->angle - b->init_angle;
                    while (alto_dev > 180.0f) alto_dev -= 360.0f;
                    while (alto_dev < -180.0f) alto_dev += 360.0f;
                }
                int tombando = alto && fabsf(alto_dev) > 0.5f &&
                               fabsf(alto_dev) < 80.0f;
                /* v75 sleep: corpo apoiado e quase parado para
                 * de acumular energia das juntas (cargo). */
                /* v192: conjunto cargo+rodas em contato de
                 * empurrao nao zera vx pequeno (era o creep
                 * de 4,2 px/s que nunca pegava) */
                if (fabsf(b->vx) < 6.0f && !push_contact(g, b))
                    b->vx = 0.0f;
                if (fabsf(b->vy) < 30.0f &&
                    b->vy * g->gravity_dir > 0.0f) b->vy = 0.0f;
                /* corpo alto livre tambem fora do sleep: o
                 * empurrao do jogador soma ~0,6 grau/s por
                 * contato e precisa acumular p/ passar do
                 * equilibrio da base; em repouso av=0 e a
                 * gravidade restaura abaixo do equilibrio. */
                /* v184: viga longa com dobradica tambem fora
                 * do sleep angular (zerar av<4 a cada subpasso
                 * fazia a queda andar em catraca de ~3
                 * graus/s); quem segura em repouso e o clamp
                 * de penetracao, que zera av sem suporte
                 * tombando. */
                int viga = b->w > b->h * 2.0f &&
                           body_has_joint(g, i);
                if (fabsf(b->ang_vel) < 4.0f && !alto && !viga)
                    b->ang_vel = 0.0f;
                float fr = 1.0f - (disco ? (0.35f + b->frc * 0.35f)
                                    : alto ? (2.5f + b->frc * 6.0f)
                                           : (1.0f + b->frc * 3.0f)) * sdt;
                /* tombando: amortecimento baixo na queda,
                 * absorcao de impacto ao deitar (dev>55:
                 * sem isso o poste passava de 110 graus,
                 * assentava atravessado no pe da rampa e
                 * prendia o jogador; deitado, o atrito da
                 * base segura). */
                float fa = 1.0f - (tombando
                                        ? (fabsf(alto_dev) > 55.0f
                                               ? (3.0f + b->frc * 6.0f)
                                               : (0.25f + b->frc * 0.75f))
                                    : viga ? (0.25f + b->frc * 0.75f)
                                    : alto ? ((lv->id == 2 && strcmp(b->name,"wood2")==0) ? (0.8f + b->frc * 2.0f) : (2.5f + b->frc * 8.0f))
                                           : (1.0f + b->frc * 4.0f)) * sdt;
                if (disco) {
                    if (b->vx > 420.0f) b->vx = 420.0f;
                    if (b->vx < -420.0f) b->vx = -420.0f;
                    b->ang_vel = b->vx / b->radius * 57.2958f;
                }
                if (fr < 0.0f) fr = 0.0f;
                if (fa < 0.0f) fa = 0.0f;
                b->vx *= fr;
                b->ang_vel *= fa;
            }
        }
        for (iter = 0; iter < 16; iter++) /* v82: cadeia longa precisa propagar */
            for (j = 0; j < lv->joint_count; j++) {
                Rb4Joint *jt2 = &lv->joints[j];
                if ((jt2->a >= 0 && lv->body_sleep[jt2->a]) ||
                    (jt2->b >= 0 && lv->body_sleep[jt2->b]))
                    continue; /* v105: conjunto dormindo */
                joint_solve(g, jt2);
            }
        /* v82 (PBD): velocidade de corpo com junta deriva do
         * deslocamento real do subpasso. Sem isto a correcao
         * posicional segurava a posicao mas vy residual (~200)
         * mantinha a cadeia esticada/cedida dezenas de px. */
        for (i = 0; i < lv->body_count; i++) {
            Rb4Body *b = &lv->bodies[i];
            int has_joint = 0;
            if (b->dynamic != 2) continue;
            if (b->kind == RB4_BODY_BUTTON ||
                (b->kind == RB4_BODY_DOOR && (b->flag & 4)) ||
                (b->flag & 16) || (b->flag & 8) ||
                strcmp(b->name, "lift") == 0 ||
                (b->sensor && b->kind == RB4_BODY_WHEEL))
                continue;
            for (j = 0; j < lv->joint_count; j++)
                if (lv->joints[j].a == i || lv->joints[j].b == i) {
                    has_joint = 1; break;
                }
            if (!has_joint) continue;
            b->vx += ((b->x - sub_x[i]) / sdt - b->vx) * 1.0f;
            b->vy += ((b->y - sub_y[i]) / sdt - b->vy) * 1.0f;
            push_cap(g, b); /* v170/v178: PBD nao reacelera */
            if (b->vy > lv->terminal_velocity)
                b->vy = lv->terminal_velocity; /* v106 */
            if (b->vy < -lv->terminal_velocity)
                b->vy = -lv->terminal_velocity;
        }
        /* v192 (Lucas img4: cargo girando sozinho e nao
         * assentando): angulo do conjunto cargo+rodas segue
         * a inclinacao do terreno sob as rodas, taxa max
         * 60 graus/s, clamp +-40 do inicial (fase 66 mantem
         * o clamp proprio de +-32). Sem dinamica angular
         * propria, a correcao das juntas girava de uma vez
         * (128 graus/s) e terminava inclinado no plano. */
        for (i = 0; i < lv->body_count; i++) {
            Rb4Body *b = &lv->bodies[i];
            Rb4Body *w1 = NULL, *w2 = NULL;
            float s1, s2, alvo, dd, passo;
            int wi;
            if (b->kind != RB4_BODY_CRATE || lv->body_sleep[i])
                continue;
            for (wi = 0; wi < lv->body_count; wi++) {
                Rb4Body *w = &lv->bodies[wi];
                if (w->kind != RB4_BODY_WHEEL ||
                    !bodies_linked(g, i, wi)) continue;
                if (!w1 || w->x < w1->x) { w2 = w1; w1 = w; }
                else if (!w2 || w->x > w2->x) w2 = w;
            }
            if (!w1 || !w2 || w2->x - w1->x < 20.0f) continue;
            if (!rb4_terrain_surface_y(g, w1->x,
                    w1->y + w1->radius - 90.0f,
                    w1->y + w1->radius + 90.0f, &s1) ||
                !rb4_terrain_surface_y(g, w2->x,
                    w2->y + w2->radius - 90.0f,
                    w2->y + w2->radius + 90.0f, &s2))
                continue;
            if (fabsf(s1 - (w1->y + w1->radius)) > 30.0f ||
                fabsf(s2 - (w2->y + w2->radius)) > 30.0f)
                continue; /* no ar: nao forca angulo */
            alvo = atan2f(s2 - s1, w2->x - w1->x) * 57.2958f;
            if (alvo > b->init_angle + 40.0f)
                alvo = b->init_angle + 40.0f;
            if (alvo < b->init_angle - 40.0f)
                alvo = b->init_angle - 40.0f;
            dd = alvo - b->angle;
            while (dd > 180.0f) dd -= 360.0f;
            while (dd < -180.0f) dd += 360.0f;
            passo = 60.0f * sdt;
            if (dd > passo) dd = passo;
            if (dd < -passo) dd = -passo;
            b->angle += dd;
            b->ang_vel = sdt > 0.0f ? dd / sdt : 0.0f;
        }
        /* v164: contato de repouso do corpo com dobradica: se
         * o passo angular aumentou a penetracao em outro corpo
         * ou no terreno, volta o angulo e para de girar (apoiado
         * nao atravessa o suporte/chao; saindo do contato a
         * penetracao diminui e o giro continua). */
        for (i = 0; i < lv->body_count; i++) {
            Rb4Body *b = &lv->bodies[i];
            float alx, aly, clx, cly, pen_new, pen_old, keep_ang;
            if (lv->body_sleep[i]) continue;
            if (!body_gravity_torque(g, i, b, &alx, &aly, &clx, &cly))
                continue;
            if (fabsf(b->angle - sub_ang[i]) < 0.001f) continue;
            pen_new = body_penetration(g, i, b);
            if (pen_new <= 2.5f) continue;
            keep_ang = b->angle;
            b->angle = sub_ang[i];
            pen_old = body_penetration(g, i, b);
            /* Aprofundar penetracao acima do repouso trava
             * (margem maior deixava a viga atravessar o suporte/
             * chao um pouco por subpasso); girar saindo do
             * contato continua. Ponta da dobradica embutida nao
             * entra na conta (exclusao perto da ancora).
             * v176: tentou-se interpolar o passo ate a
             * penetracao de repouso p/ a viga acompanhar o
             * poste, mas virou catraca: a prancha da fase 8
             * (plane1, dobradica) caia sozinha ate 90 graus
             * no idle (a correcao das juntas reduzia a
             * penetracao a cada subpasso e o clamp deixava
             * girar mais um pouco). A queda natural vem do
             * poste tombando com aceleracao e do atrito
             * angular baixo; o clamp de repouso fica como
             * na v164 aprovada. */
            if (pen_new > pen_old + 0.02f) {
                /* v184 (Lucas: caida artificial/"pesada"):
                 * se o suporte sob a viga esta tombando
                 * (poste girando), a viga ACOMPANHA o
                 * suporte: bissecciona o passo angular ate
                 * a penetracao de repouso em vez de voltar
                 * o angulo inteiro e zerar a velocidade
                 * (era isso que congelava a viga em -0,27
                 * grau por ~0,6 s e depois soltava em
                 * chicote). Suporte parado: comportamento
                 * antigo (sem catraca -- prancha da fase 8
                 * nao cai sozinha no idle). */
                int suporte_tombando = 0, oi;
                float bhw, bhh;
                body_half_g(g, b, &bhw, &bhh);
                for (oi = 0; oi < lv->body_count; oi++) {
                    Rb4Body *o = &lv->bodies[oi];
                    float ohw, ohh;
                    if (oi == i || o->sensor || o->dynamic != 2)
                        continue;
                    if (fabsf(o->ang_vel) < 3.0f) continue;
                    body_half_g(g, o, &ohw, &ohh);
                    if (fabsf(o->x - b->x) > bhw + ohw + 8.0f ||
                        fabsf(o->y - b->y) > bhh + ohh + 8.0f)
                        continue;
                    suporte_tombando = 1;
                    break;
                }
                if (suporte_tombando) {
                    float lo = sub_ang[i], hi = keep_ang;
                    float lim = pen_old + 0.02f;
                    int it;
                    for (it = 0; it < 10; it++) {
                        float mid = (lo + hi) * 0.5f, pm;
                        b->angle = mid;
                        pm = body_penetration(g, i, b);
                        if (pm <= lim) lo = mid;
                        else hi = mid;
                    }
                    b->angle = lo;
                    /* velocidade = acompanhamento real do
                     * suporte neste subpasso (sem energia
                     * guardada p/ chicote quando soltar) */
                    b->ang_vel = (lo - sub_ang[i]) / sdt;
                    { float cap = lv->id == 2 ? 70.0f : 75.0f;
                      if (b->ang_vel > cap) b->ang_vel = cap;
                      if (b->ang_vel < -cap) b->ang_vel = -cap; }
                } else {
                    b->angle = sub_ang[i];
                    b->ang_vel = 0.0f; /* fica no angulo anterior */
                }
            } else {
                b->angle = keep_ang;
            }
        }
        /* v84: prancha/ponte suspensa por corda (fase 7) nao pode
         * girar ate ficar em pe. A correcao posicional das juntas
         * injetava angulo sem torque restaurador: mesmo parada a
         * bridge derivava 0->30 graus em 18 s e com o jogador na
         * ponta passava de 90 graus em 1 s (softlock). Corpo largo
         * com junta rope ganha restauracao de pendulo para o
         * angulo inicial e limite de +-50 graus; o balanco normal
         * (inclinar com o peso) continua. */
        for (i = 0; i < lv->body_count; i++) {
            Rb4Body *b = &lv->bodies[i];
            float diff;
            /* v103: beamPlat 28 nao excursiona 593px nem afunda
             * 84px: limite de curso do pendulo-ferry. */
            if (strcmp(b->name, "beamPlat") == 0) {
                /* v104: sem jogador em cima, volta ao repouso
                 * (fugia +180/+40 e ficava no canto do clamp). */
                if (!player_on_body(g, b)) {
                    float f2 = 6.0f * sdt;
                    if (f2 > 1.0f) f2 = 1.0f;
                    b->x += (b->init_x - b->x) * f2;
                    b->y += (b->init_y - b->y) * f2;
                    b->vx *= 0.85f; b->vy *= 0.85f;
                }
                if (b->x > b->init_x + 180.0f) { b->x = b->init_x + 180.0f; if (b->vx > 0.0f) b->vx = 0.0f; }
                if (b->x < b->init_x - 180.0f) { b->x = b->init_x - 180.0f; if (b->vx < 0.0f) b->vx = 0.0f; }
                if (b->y > b->init_y + 40.0f) { b->y = b->init_y + 40.0f; if (b->vy > 0.0f) b->vy = 0.0f; }
            }
            /* v105: polia sem jogador (em nenhuma prancha)
             * volta ao repouso. */
            if (b->dynamic == 2 &&
                body_joint(g, i, RB4_JOINT_PULLEY) &&
                !player_on_body(g, b) &&
                !(body_joint(g, i, RB4_JOINT_PULLEY)->a >= 0 &&
                  body_joint(g, i, RB4_JOINT_PULLEY)->a != i &&
                  player_on_body(g, &lv->bodies[
                      body_joint(g, i, RB4_JOINT_PULLEY)->a])) &&
                !(body_joint(g, i, RB4_JOINT_PULLEY)->b >= 0 &&
                  body_joint(g, i, RB4_JOINT_PULLEY)->b != i &&
                  player_on_body(g, &lv->bodies[
                      body_joint(g, i, RB4_JOINT_PULLEY)->b]))) {
                float f2 = 1.5f * sdt;
                if (f2 > 1.0f) f2 = 1.0f;
                b->y += (b->init_y - b->y) * f2;
                b->vy *= 0.9f;
            }
            if (b->dynamic != 2) continue;
            /* v116: prancha de corrente (2+ juntas revolute,
             * 32/33/35/42/44) tambem ganha mola/clamp --
             * capotava sob o jogador parado fora do centro.
             * Gangorra de 1 junta (21) nao muda. */
            if (!((b->w >= b->h * 2.0f &&
                   body_joint(g, i, RB4_JOINT_ROPE)) ||
                  (strncmp(b->name, "plank", 5) == 0 &&
                   body_joint_count(g, i, RB4_JOINT_REVOLUTE) >= 2)))
                continue;
            diff = b->angle - b->init_angle;
            while (diff > 180.0f) diff -= 360.0f;
            while (diff < -180.0f) diff += 360.0f;
            /* v165 (Lucas: plataformas de corrente 12% mais
             * flexiveis): mola angular /1,12 nas plataformas
             * penduradas (corda larga ou prancha de corrente
             * revolute), exceto beamPlat (ferry roteirizado
             * da 28). Peso/torque do jogador x1,12 abaixo. */
            {
                float flex = strcmp(b->name, "beamPlat") == 0
                                 ? 1.0f : 1.12f;
                /* v166 (Lucas fase 7: gangorra/rampa): mola
                 * bem mais fraca so na bridge da fase 7. */
                float spring = (lv->id == 7 &&
                                strcmp(b->name, "bridge") == 0)
                                   ? 4.0f : 42.0f;
                b->ang_vel += (-diff * spring / flex -
                               b->ang_vel * 4.5f) * sdt; /* v100 */
            }
            if (diff > 28.0f) {
                b->angle = b->init_angle + 28.0f;
                if (b->ang_vel > 0.0f) b->ang_vel = 0.0f;
            } else if (diff < -28.0f) {
                b->angle = b->init_angle - 28.0f;
                if (b->ang_vel < 0.0f) b->ang_vel = 0.0f;
            }
        }
        /* v195 (fase 11, ponte despejava a caixa): a
         * bridge revolute da 11 apoia as duas pontas nos
         * platos y581 (topo da ponte y581,5; pontas
         * x3157/3629 junto aos platos que terminam/
         * comecam em x3152/3638). No Box2D original a
         * colisao ponta x plato segura a inclinacao em
         * poucos graus; aqui o torque do jogador (dx*9)
         * sem colisao ponta x terreno girava ate o limite
         * XML de 72 graus e despejava caixa+jogador no
         * fosso, impossibilitando a rota do video (caixa
         * sobre a ponte ate o plato y366). Clamp de
         * +-1 grau = apoio das pontas (4 graus ja criava
         * degrau de 17px na ponta e a caixa nao subia
         * p/ o plato; 1 grau: caixa atravessa ate x3852),
         * gangorras 21/23 e jumpPlane 9 intactos. */
        if (lv->id == 11) {
            for (i = 0; i < lv->body_count; i++) {
                Rb4Body *b = &lv->bodies[i];
                float diff;
                if (strcmp(b->name, "bridge") != 0) continue;
                diff = b->angle - b->init_angle;
                while (diff > 180.0f) diff -= 360.0f;
                while (diff < -180.0f) diff += 360.0f;
                if (diff > 1.0f) {
                    b->angle = b->init_angle + 1.0f;
                    if (b->ang_vel > 0.0f) b->ang_vel = 0.0f;
                } else if (diff < -1.0f) {
                    b->angle = b->init_angle - 1.0f;
                    if (b->ang_vel < 0.0f) b->ang_vel = 0.0f;
                }
            }
        }
    }
    /* v178 (frentes A/B, itens 8/9): velocidade fantasma.
     * Corpo encostado na parede/degrau mantinha vx/vy != 0
     * para sempre com a posicao congelada (beam vx=17,
     * cargo da 66 vx=-22 empurrando o jogador imovel por
     * 40 s, beamPlat vx=49/vy=16, carrinho da 13 cunhado
     * com vy=31 perpetuo): a ejecao posicional segurava a
     * posicao mas ninguem cancelava a velocidade, e a
     * derivacao PBD das juntas a restaurava. Velocidade
     * que nao vira deslocamento no quadro e fantasma:
     * reconcilia com o deslocamento real. Corpo caindo/
     * rolando de verdade tem deslocamento ~= velocidade e
     * nao muda; roteirizado/motor fora. */
    for (i = 0; i < lv->body_count; i++) {
        Rb4Body *b = &lv->bodies[i];
        float rvx, rvy, rang;
        if (b->dynamic != 2 || b->sensor) continue;
        if (b->kind == RB4_BODY_BUTTON ||
            (b->kind == RB4_BODY_DOOR && (b->flag & 4)) ||
            (b->flag & 16) || (b->flag & 8) ||
            strcmp(b->name, "lift") == 0)
            continue;
        if (lv->body_sleep[i]) continue;
        rvx = dt > 0.0f ? (b->x - b->prev_x) / dt : 0.0f;
        rvy = dt > 0.0f ? (b->y - b->prev_y) / dt : 0.0f;
        rang = dt > 0.0f ? (b->angle - b->prev_angle) / dt : 0.0f;
        if (fabsf(rvx) < 6.0f && fabsf(b->vx) > 6.0f &&
            fabsf(rvy) < 60.0f)
            b->vx = rvx;
        if (fabsf(rvy) < 6.0f && fabsf(b->vy) > 6.0f &&
            b->grounded)
            b->vy = rvy;
        if (fabsf(rang) < 2.0f && fabsf(b->ang_vel) > 4.0f &&
            b->grounded)
            b->ang_vel = rang;
    }
    /* v178 (frente A 3): resistencia de rolamento do
     * conjunto kind1+rodas aplicada DEPOIS da derivacao
     * PBD (a de 0,55/s na integracao era cancelada pela
     * derivacao: cargo solto rolava 512 px em 20 s ainda
     * a -10 px/s). Sem empurrao e sem jogador a bordo:
     * com jogador dentro (66 descendo) ou empurrando, o
     * comportamento aprovado nao muda. */
    for (i = 0; i < lv->body_count; i++) {
        Rb4Body *b = &lv->bodies[i];
        int aboard;
        int apoiado = b->grounded;
        if (b->kind != RB4_BODY_CRATE || b->dynamic != 2)
            continue;
        /* quem toca o chao sao as rodas do conjunto */
        for (j = 0; j < lv->joint_count && !apoiado; j++) {
            Rb4Joint *jt = &lv->joints[j];
            int oi = jt->a == i ? jt->b :
                     jt->b == i ? jt->a : -1;
            if (oi >= 0 && oi < lv->body_count &&
                lv->bodies[oi].grounded)
                apoiado = 1;
        }
        if (!apoiado || push_contact(g, b)) continue;
        /* A bordo de verdade: em cima do corpo (carry).
         * Jogador ao lado no bolso (64 solto, 66 descendo)
         * nao isenta: na descida a gravidade da ladeira
         * vence a resistencia; no plano ela para o cargo. */
        aboard = player_on_body(g, b) ||
                 /* bolso na frente do cargo descendo (66):
                  * jogador a frente, perto, no sentido do
                  * movimento -- resistencia ali separava
                  * jogador e cargo e ele caia do bolso.
                  * Rolando p/ longe do jogador (64 solto)
                  * a resistencia vale. */
                 (fabsf(g->px - b->x) <
                      b->w * 0.5f + lv->player_radius + 60.0f &&
                  fabsf(g->py - b->y) <
                      b->h * 0.5f + lv->player_radius + 60.0f &&
                  (g->px - b->x) * b->vx > 0.0f &&
                  fabsf(b->vx) > 90.0f);
        if (aboard) continue;
        b->vx *= 1.0f - 0.55f * dt;
        if (fabsf(b->vx) < 4.0f) b->vx = 0.0f;
        for (j = 0; j < lv->joint_count; j++) {
            Rb4Joint *jt = &lv->joints[j];
            int oi = jt->a == i ? jt->b :
                     jt->b == i ? jt->a : -1;
            if (oi >= 0 && oi < lv->body_count &&
                lv->bodies[oi].kind == RB4_BODY_WHEEL) {
                lv->bodies[oi].vx *= 1.0f - 0.55f * dt;
                if (fabsf(lv->bodies[oi].vx) < 4.0f)
                    lv->bodies[oi].vx = 0.0f;
            }
        }
    }
    /* Carrega o jogador sobre corpo que se moveu. */
    for (i = 0; i < lv->body_count; i++) {
        Rb4Body *b = &lv->bodies[i];
        if (b->sensor) continue;
        if (strncmp(b->name, "hamPatch", 8) == 0) continue;
        /* v168 (fase 40): prensa fora do carry. Encostado na
         * borda de baixo dela o player_on_body satisfazia o
         * teste e o jogador subia colado na parte de baixo
         * (elevador), parado no ar no topo. Prensa continua
         * matando/empurrando pela colisao; botao sob ela
         * continua utilizavel. */
        if (b->kind == RB4_BODY_HAMMER) continue;
        if (b->kind == RB4_BODY_DOOR && v71_door_open(g, b)) continue;
        if (!player_filter(g, b->cat, b->mask)) continue;
        if (player_on_body(g, b) && g->vy * g->gravity_dir >= -60.0f) {
            float carry_dy = b->y - b->prev_y;
            /* v166 (Lucas fase 4: rampa virou trampolim):
             * teto na subida do carregamento, sem catapulta. */
            if (carry_dy * g->gravity_dir < -260.0f * dt)
                carry_dy = -260.0f * dt * g->gravity_dir;
            g->px += b->x - b->prev_x;
            g->py += carry_dy;
            /* v75: peso do jogador bascula prancha/gangorra
             * (revolute 21/23, rope 26, pulley 34): torque
             * proporcional ao afastamento do centro/pivo. */
            if (b->dynamic == 2 && !(b->flag & 8) &&
                !(b->flag & 16)) {
                int idx = i;
                float dx = g->px - b->x;
                /* v165: +12% de flexibilidade nas plataformas
                 * de corrente (ver mola angular acima). */
                float flex = (b->w >= b->h * 2.0f &&
                              strcmp(b->name, "beamPlat") != 0)
                                 ? 1.12f : 1.0f;
                if (strncmp(b->name, "plank", 5) == 0 &&
                    body_joint_count(g, idx, RB4_JOINT_REVOLUTE) >= 2)
                    /* v116: corrente nao e gangorra (ganho da
                     * corda); 9.0 realimentava ate capotar. */
                    b->ang_vel += dx * 2.5f * flex * dt *
                                  g->gravity_dir;
                else if (body_joint(g, idx, RB4_JOINT_REVOLUTE))
                    b->ang_vel += dx * 9.0f * dt * g->gravity_dir;
                else if (body_joint(g, idx, RB4_JOINT_ROPE))
                    /* v84: corda nao e gangorra; ganho menor p/
                     * prancha inclinar sem capotar.
                     * v166 (Lucas fase 7): a bridge da 7 E
                     * gangorra/rampa, ganho de gangorra. */
                    b->ang_vel += dx *
                        ((lv->id == 7 &&
                          strcmp(b->name, "bridge") == 0)
                             ? 22.0f : 2.5f * flex) * dt *
                        g->gravity_dir;
                if (body_joint(g, idx, RB4_JOINT_ROPE))
                    b->vy += 180.0f * flex * dt * g->gravity_dir;
                /* v161 frenteC (jumper 14): jogador sobre
                 * corpo dinamico com junta de revolucao
                 * (carrinho sobre rodas) segurando a direcao
                 * empurra o conjunto; sem isso o peso no
                 * centro nao gerava torque e o carrinho nao
                 * descia a ladeira com o jogador. */
                if (body_joint(g, idx, RB4_JOINT_REVOLUTE) &&
                    g->input_axis != 0.0f)
                    b->vx += g->input_axis * 300.0f * dt;
                /* v191: prancha/cabine de corrente balanca com
                 * o peso/momentum de quem esta em cima (antes
                 * variava +-1 px empurrando 10 s na fase 32). */
                if ((strncmp(b->name, "plank", 5) == 0 ||
                     strncmp(b->name, "cabine", 6) == 0) &&
                    body_joint_count(g, idx,
                                     RB4_JOINT_REVOLUTE) >= 2) {
                    b->vx += g->input_axis * 900.0f * dt;
                    b->vx += (g->vx - b->vx) * 4.0f * dt;
                    if (b->vx > 280.0f) b->vx = 280.0f;
                    if (b->vx < -280.0f) b->vx = -280.0f;
                }
                /* v168 (fase 26): prancha pendurada por corda
                 * em nail/ancora recebe o mesmo empurrao
                 * horizontal do revolute; sem ele o vao de
                 * 707 px entre as pranchas era impossivel
                 * (alcance de pulo ~532). Escopo restrito:
                 * so plank com corda p/ corpo nail* (unico
                 * caso no jogo); cadeias 19/24/28 intactas. */
                if (g->input_axis != 0.0f &&
                    strncmp(b->name, "plank", 5) == 0) {
                    int jj;
                    for (jj = 0; jj < lv->joint_count; jj++) {
                        Rb4Joint *rj2 = &lv->joints[jj];
                        int outro;
                        if (rj2->type != RB4_JOINT_ROPE) continue;
                        if (rj2->a == idx) outro = rj2->b;
                        else if (rj2->b == idx) outro = rj2->a;
                        else continue;
                        if (outro >= 0 && outro < lv->body_count &&
                            strncmp(lv->bodies[outro].name,
                                    "nail", 4) == 0) {
                            /* empurrao + atrito: a prancha
                             * acompanha o embalo de quem corre
                             * sobre ela (so o empurrao de 300
                             * movia a prancha ~28 px e o vao
                             * continuava impossivel). */
                            b->vx += g->input_axis * 600.0f * dt;
                            b->vx += (g->vx - b->vx) * 8.0f * dt;
                            /* troca de momento: quem corre
                             * sobre a prancha perde embalo p/
                             * ela (senao atravessa e cai sem
                             * balancar, como antes) e o
                             * amortecimento generico de corda
                             * larga nao mata o pendulo com o
                             * jogador em cima. */
                            /* velocidade de corrida e relativa
                             * a prancha: pular dela herda o
                             * balanco (sem isso o alcance era
                             * o de chao parado e o jogador
                             * passava por baixo da plank2). */
                            g->vx += (b->vx +
                                      g->input_axis *
                                          lv->max_speed -
                                      g->vx) * 2.0f * dt;
                            b->vx *= 1.0f + 0.8f * dt;
                            break;
                        }
                    }
                }
                {
                    Rb4Joint *pj = body_joint(g, idx,
                                              RB4_JOINT_PULLEY);
                    if (pj) {
                        Rb4Body *o = NULL;
                        if (pj->a == idx && pj->b >= 0)
                            o = &lv->bodies[pj->b];
                        else if (pj->b == idx && pj->a >= 0)
                            o = &lv->bodies[pj->a];
                        b->vy += 300.0f * dt * g->gravity_dir;
                        b->ang_vel += dx * 2.0f * dt *
                                      g->gravity_dir;
                        if (o && o->dynamic == 2)
                            o->vy -= 300.0f * dt * g->gravity_dir;
                    }
                }
            }
        }
    }
    /* v111: corpo dinamico solto (sem junta, nao-sensor)
     * perdido fora da fase volta ao inicio, como a pedra
     * especial (v108). Disco beam1 (16/18/20/22/25) caido
     * na agua/fosso caia para sempre (y=157894 em 30 s na
     * sonda) e a fase ficava sem o disco: softlock brando,
     * recuperacao so via morte/RB. Com junta nao mexe
     * (cargo+rodas, pranchas, lifts seguem o mecanismo). */
    for (i = 0; i < lv->body_count; i++) {
        Rb4Body *b = &lv->bodies[i];
        int j, has_joint = 0;
        if (b->dynamic != 2 || b->sensor) continue;
        if (b->kind == RB4_BODY_BUTTON ||
            b->kind == RB4_BODY_DOOR ||
            b->kind == RB4_BODY_HAMMER ||
            b->kind == RB4_BODY_WHEEL) continue;
        if (b->y <= lv->height + 240.0f && b->y >= -600.0f &&
            b->x >= -240.0f && b->x <= lv->width + 240.0f)
            continue;
        for (j = 0; j < lv->joint_count; j++)
            if (lv->joints[j].a == i || lv->joints[j].b == i) {
                has_joint = 1; break;
            }
        if (has_joint) {
            /* v136: cargo (64/65/66/69) empurrado p/ fosso
             * caia p/ sempre com as rodas: softlock brando.
             * Fora dos limites, conjunto cargo+rodas volta
             * ao init, como no respawn. Outras juntas nao.
             * v167: jumper+rodas idem (caia para sempre,
             * y=78416 em 60 s de idle). */
            if (strncmp(b->name, "cargo", 5) == 0 ||
                strcmp(b->name, "jumper") == 0) {
                int k;
                for (k = 0; k < lv->body_count; k++) {
                    Rb4Body *o = &lv->bodies[k];
                    int linked = (k == i);
                    for (j = 0; j < lv->joint_count && !linked; j++)
                        if ((lv->joints[j].a == i &&
                             lv->joints[j].b == k) ||
                            (lv->joints[j].b == i &&
                             lv->joints[j].a == k))
                            linked = 1;
                    if (!linked) continue;
                    o->x = o->prev_x = o->init_x;
                    o->y = o->prev_y = o->init_y;
                    o->angle = o->prev_angle = o->init_angle;
                    o->vx = o->vy = o->ang_vel = 0.0f;
                    o->grounded = 0;
                    if (k == i) o->state = 0;
                }
            }
            continue;
        }
        b->x = b->init_x; b->y = b->init_y;
        b->prev_x = b->x; b->prev_y = b->y;
        b->vx = b->vy = 0.0f;
        b->angle = b->init_angle; b->ang_vel = 0.0f;
    }
}

static void collide_player_bodies(Rb4Game *g)
{
    Rb4Level *lv = &g->level;
    float r = lv->player_radius;
    int i, j, iter, pi;
    /* v168 (chefe 45, ato C): resgate do bolso sobre as
     * prensas recolhidas. hamPatch ja era excluido da
     * colisao do jogador e a face de cima da cabeca nao
     * apoia mais (acima), mas o canto diagonal das cabecas
     * vizinhas ainda cunhava o jogador a py~200 sem descer
     * (softlock: so restart perdendo a luta). No ato C nao
     * ha como estar legitimamente acima de py230 (pulo do
     * chao py~356, quique no chefe py~255): desce direto
     * p/ a arena, mantendo HP/fase/vidas. */
    if (lv->id == 45 && lv->boss.phase == 2 &&
        g->py < 230.0f) {
        g->px = g->respawn_x;
        g->py = g->respawn_y;
        g->vx = g->vy = 0.0f;
    }
    for (i = 0; i < lv->body_count; i++) {
        Rb4Body *b = &lv->bodies[i];
        float hw, hh;
        int np;
        if (b->sensor) continue;
        if (strncmp(b->name, "hamPatch", 8) == 0) continue;
        /* v204 (auditoria v203, porta L29 e irmas flag4):
         * porta de botao aberta continua solida na posicao
         * real enquanto desliza (antes state=1 pulava a
         * colisao e dava p/ atravessar a porta ainda
         * fechada na tela; ao fechar, state=0 com ela ainda
         * em cima virava parede invisivel). Porta de
         * chave/saida aberta some, como antes. O hold v104
         * segue pausando o fechamento com o jogador no vao,
         * sem esmagar. */
        if (b->kind == RB4_BODY_DOOR && v71_door_open(g, b) &&
            !(b->flag & 4)) continue;
        if (!player_filter(g, b->cat, b->mask)) continue;
        body_half_g(g, b, &hw, &hh);
        /* v204: centro dentro de porta fechada (fechou com
         * o jogador dentro): ejeta p/ o lado mais proximo
         * do centro da porta, sem dano e sem atravessar
         * p/ o outro lado. A ejecao generica por aresta
         * mais proxima sempre jogava p/ a esquerda na
         * porta fina da L29 (x1571..1581), mesmo entrando
         * pela direita (centro em 1578 saia em 1539). */
        if (b->kind == RB4_BODY_DOOR && b->radius <= 0.0f &&
            (!v71_door_open(g, b) || (b->flag & 4)) &&
            point_in_body_g(g, b, g->px, g->py)) {
            float minx = 1e18f, maxx = -1e18f;
            float miny = 1e18f, maxy = -1e18f;
            int pi2, np2 = body_poly_total(g, b);
            for (pi2 = 0; pi2 < np2; pi2++) {
                int nv2, vi2;
                const float (*v2)[2] =
                    body_poly_verts(g, b, pi2, &nv2);
                for (vi2 = 0; vi2 < nv2; vi2++) {
                    float wx, wy;
                    poly_world_vert(b, v2, vi2, &wx, &wy);
                    if (wx < minx) minx = wx;
                    if (wx > maxx) maxx = wx;
                    if (wy < miny) miny = wy;
                    if (wy > maxy) maxy = wy;
                }
            }
            if (maxx > minx && maxy > miny) {
                if (maxy - miny >= maxx - minx) {
                    if (g->px < (minx + maxx) * 0.5f) {
                        g->px = minx - r;
                        if (g->vx > 0.0f) g->vx = 0.0f;
                    } else {
                        g->px = maxx + r;
                        if (g->vx < 0.0f) g->vx = 0.0f;
                    }
                } else {
                    if (g->py < (miny + maxy) * 0.5f) {
                        g->py = miny - r;
                        if (g->vy > 0.0f) g->vy = 0.0f;
                    } else {
                        g->py = maxy + r;
                        if (g->vy < 0.0f) g->vy = 0.0f;
                    }
                }
                continue;
            }
        }
        /* v192 (Lucas img8 fase 6): embaixo do lift descendo,
         * com chao logo abaixo, esmaga e vira anjo (mesma
         * morte da serra eletrica), em vez de ejetar p/ cima
         * da prancha. Centro sob o trecho da prancha
         * (x-225..x), abaixo do topo, cabeca no fundo.
         * Nao usar b->vy (media da junta zera); cycle_dir>0
         * e descendo. Montado em cima nao dispara. */
        if (strcmp(b->name, "lift") == 0 && b->cycle_dir > 0 &&
            g->gravity_dir > 0.0f &&
            g->px > b->x - 225.0f && g->px < b->x &&
            g->py > b->y - 11.25f &&
            g->py - r < b->y + 11.25f) {
            float surf;
            int apoiado = g->grounded ||
                (rb4_terrain_surface_y(g, g->px, g->py,
                                       lv->height + 400.0f,
                                       &surf) &&
                 surf - (g->py + r) < 20.0f);
            if (apoiado) {
                if (g->spawn_invuln_t <= 0.0f) {
                    g->invuln_t = 0.0f;
                    instant_death_kind(g, RB4_DEATH_SAW,
                                       g->px, b->y + 11.25f);
                }
                if (g->state != RB4_STATE_JOGANDO) return;
            }
        }
        if (strcmp(b->name, "plane1") == 0 && b->w > 120.0f &&
              b->h > 120.0f &&
            lv->id <= 15 && scaffold_climb_ready(g, b)) {
            /* v166 (Lucas fase 4: "algo invisivel"): sem
             * v176 frente D: apoio do X so com o carrinho
             * ja empurrado ate a parede; antes, pular no
             * carrinho subia por cima sem empurrar.
             * degraus invisiveis de largura total. Apoio
             * one-way so onde ha madeira visivel: barra
             * inferior entre os postes e as diagonais do X.
             * Entrar no meio pelo chao (empurrar as rodas)
             * nao encosta em nada disso. */
            {
                float lx0 = b->x + 8.0f, rx0 = b->x + b->w - 8.0f;
                float top_y = b->y + 30.0f * g->gravity_dir;
                float bot_y = b->y + 150.0f * g->gravity_dir;
                float segs[3][4] = {
                    { lx0, bot_y, rx0, bot_y },
                    { lx0, top_y, rx0, bot_y },
                    { rx0, top_y, lx0, bot_y }
                };
                int si;
                for (si = 0; si < 3; si++) {
                    float x1 = segs[si][0], y1 = segs[si][1];
                    float x2 = segs[si][2], y2 = segs[si][3];
                    float lo = x1 < x2 ? x1 : x2;
                    float hi = x1 < x2 ? x2 : x1;
                    float sy, diff;
                    if (g->px < lo || g->px > hi) continue;
                    if (g->vy * g->gravity_dir < -20.0f) continue;
                    sy = y1 + (y2 - y1) * (g->px - x1) / (x2 - x1);
                    diff = (g->py + r * g->gravity_dir - sy) *
                           g->gravity_dir;
                    if (diff > -26.0f && diff < 22.0f) {
                        g->py = sy - r * g->gravity_dir;
                        g->grounded = 1;
                        if (g->vy * g->gravity_dir > 0.0f)
                            g->vy = 0.0f;
                    }
                }
            }
        }
        if ((fabsf(g->px - b->x) > hw + r + 40.0f ||
             fabsf(g->py - b->y) > hh + r + 40.0f) &&
            /* v239: jogador dentro do bolso da viga da
             * fase 2 pode estar alem do broadphase do
             * centro dela; sem a excecao o lift de dentro
             * era cortado. Por fora nada levanta. */
            !(lv->id == 2 && strcmp(b->name, "wood1") == 0 &&
              fabsf(b->angle - b->init_angle) > 20.0f &&
              fabsf(g->px - b->x) < 430.0f &&
              g->py > b->y))
            continue;
        if (b->radius > 0.0f) {
            float dx = g->px - b->x, dy = g->py - b->y;
            float rr = r + b->radius;
            float d2 = dx * dx + dy * dy;
            if (d2 < rr * rr && d2 > 0.01f) {
                float d = sqrtf(d2);
                float nx = dx / d, ny = dy / d;
                g->px += nx * (rr - d);
                g->py += ny * (rr - d);
                if (ny * g->gravity_dir < -0.5f) {
                    g->grounded = 1;
                    if (g->vy * g->gravity_dir > 0.0f) g->vy = 0.0f;
                }
                if (b->dynamic == 2 && fabsf(nx) > 0.5f) {
                    if (body_wall_ahead(g, b, -nx > 0.0f ? 1.0f : -1.0f))
                        b->vx = 0.0f;
                    else
                        b->vx += -nx * (140.0f + b->frc * 160.0f) *
                                 RB4_FIXED_DT;
                    /* v170 (fase 13): rodas do carrinho com o
                     * mesmo teto de contato do box1 (150). */
                    push_cap(g, b); /* v178 */
                }
            }
            continue;
        }
        /* v105: suporte explicito da hide larga (22/24/25:
         * afundava 0,07px/frame ate cruzar o topo e cair
         * atraves). Snap como os degraus do andaime v103. */
        if (b->one_side && strncmp(b->name, "hide", 4) == 0 &&
            hw > hh && fabsf(g->px - b->x) < hw + r * 0.4f &&
            g->vy * g->gravity_dir >= -20.0f) {
            float top = b->y - hh * g->gravity_dir;
            float diff = (g->py + r * g->gravity_dir - top) *
                         g->gravity_dir;
            if (diff > -26.0f && diff < 22.0f) {
                g->py = top - r * g->gravity_dir;
                g->grounded = 1;
                if (g->vy * g->gravity_dir > 0.0f) g->vy = 0.0f;
            }
        }
        /* v165 (Lucas preso sob a viga da fase 2): jogador
         * sob corpo com dobradica empurrando para a ponta
         * livre levanta a ponta, como no fisico original.
         * No bolso ele nem toca a rampa (quem prende e a
         * ponta do poste caido), por isso o gatilho e por
         * posicao+input, nao por contato. Sem jogador
         * embaixo empurrando, a queda aprovada nao muda.
         * v183: viga mais leve (Lucas: moeda impossivel,
         * viga "pesada") -- levantamento 300 -> 600
         * graus/s^2, teto 20 -> 40 graus/s, zona maior e
         * cunha por baixo empurrando p/ a dobradica
         * tambem levanta (hinge_lift_dir); em cima da
         * rampa nao levanta. */
        /* v238/v239: aproximando devagar da viga caida,
         * freia p/ velocidade de empurrao SEM levantar
         * a viga (ela so levanta de dentro); sem freio
         * ele subia no poste/rampa com embalo. */
        if (lv->id == 2 && strcmp(b->name, "wood1") == 0 &&
            fabsf(b->angle - b->init_angle) > 20.0f &&
            g->input_axis > 0.0f && g->input_axis <= 0.65f &&
            g->py > 380.0f && g->px > b->x - 430.0f &&
            g->px < b->x - 80.0f && g->vx > 220.0f)
            g->vx = 220.0f;
        {
            int lift_dir = hinge_lift_dir(g, i, b);
            if (lift_dir != 0) {
                /* v184: cunhando encostado, o jogador empurra
                 * a viga (velocidade de empurrao, sem atravessar
                 * p/ cima da rampa com o embalo da corrida). */
                if (g->py > b->y &&
                    g->vx * (g->input_axis > 0.0f ? 1.0f : -1.0f)
                        > 200.0f)
                    g->vx = (g->input_axis > 0.0f ? 200.0f
                                                   : -200.0f);
                /* v184: levantamento mais leve/responsivo
                 * (1200 graus/s^2, teto 65) -- so por dentro/
                 * encostado, entao a viga sobe quando o
                 * jogador empurra por baixo, sem subir de
                 * longe pelo lado de fora. */
                /* teto do levantamento: nao passa de ~12
                 * graus do angulo inicial (suficiente p/
                 * moeda/saida; levantada ate horizontal a
                 * viga ficava travada no clamp de repouso
                 * e o jogador corria por baixo ate a parede) */
                { int entrando = lift_dir > 1 || lift_dir < -1;
                  float lim = entrando ? 32.0f : 12.0f;
                  /* v236: cunha da viga caida so levanta
                   * encostando (px a <300 da dobradica);
                   * antes disso so freia o jogador p/ nao
                   * subir a rampa com embalo -- a viga nao
                   * sobe de longe pelo lado de fora. */
                  if (entrando && lv->id == 2 &&
                      fabsf(b->angle - b->init_angle) > 20.0f &&
                      g->px < b->x - 300.0f)
                      lim = 32.0f; /* v238: sem cunha de fora */
                  /* v237/v239: dentro do bolso, antes do
                   * centro da viga, levanta mais alto (alvo
                   * 24 graus) e segura firme, sem o
                   * sobe-e-desce; alem do centro, alvo 32. */
                  else if (entrando && lv->id == 2 &&
                           fabsf(b->angle - b->init_angle) > 20.0f &&
                           g->px < b->x)
                      lim = 24.0f;
                  int sinal = lift_dir > 0 ? 1 : -1;
                  /* v237 (Lucas fase 2: plataforma indo p/
                   * cima e p/ baixo sozinha; so deve subir
                   * com o jogador dentro empurrando p/
                   * cima): o levantamento bang-bang
                   * (acelera ate o limite, gravidade derruba,
                   * acelera de novo) fazia a viga oscilar
                   * -27..-32 graus em ciclo com o jogador
                   * dentro encostado na parede empurrando.
                   * Na fase 2 o levantamento e proporcional
                   * ao alvo: sobe empurrando por dentro e
                   * SEGURA firme no alvo enquanto empurra,
                   * sem sobe-e-desce; parou de empurrar,
                   * cai uma vez e assenta. Fora do bolso
                   * nada levanta (v239). */
                  if (lv->id == 2 &&
                      (!entrando ||
                       fabsf(g->input_axis) <= 0.65f)) {
                      float alvo = b->init_angle -
                                   (float)sinal * lim;
                      float vel = (alvo - b->angle) * 8.0f;
                      if (vel > 50.0f) vel = 50.0f;
                      if (vel < -50.0f) vel = -50.0f;
                      /* so segura/sobe: nunca empurra p/
                       * baixo alem do alvo */
                      if ((sinal > 0 && vel < 0.0f) ||
                          (sinal < 0 && vel > 0.0f))
                          vel = 0.0f;
                      b->ang_vel = vel;
                  } else if ((!entrando ||
                       fabsf(g->input_axis) <= 0.65f) &&
                      ((sinal > 0 &&
                        b->angle < b->init_angle - lim) ||
                       (sinal < 0 &&
                        b->angle > b->init_angle + lim)))
                    b->ang_vel += (float)sinal * 1200.0f *
                                  RB4_FIXED_DT; }
                { float lcap = lv->id == 2 ? 50.0f : 65.0f;
                  if (lift_dir > 0 && b->ang_vel > lcap)
                      b->ang_vel = lcap;
                  if (lift_dir < 0 && b->ang_vel < -lcap)
                      b->ang_vel = -lcap; }
            }
        }
        np = body_poly_total(g, b);
        for (iter = 0; iter < 2; iter++) {
            for (pi = 0; pi < np; pi++) {
                int nv;
                const float (*v)[2] = body_poly_verts(g, b, pi, &nv);
                for (j = 0; j < nv; j++) {
                    float x1, y1, x2, y2;
                    Rb4Segment s;
                    float cx, cy, dx, dy, d2;
                    poly_world_vert(b, v, j, &x1, &y1);
                    poly_world_vert(b, v, (j + 1) % nv, &x2, &y2);
                    memset(&s, 0, sizeof(s));
                    s.x1 = x1; s.y1 = y1; s.x2 = x2; s.y2 = y2;
                    closest_on_segment(g->px, g->py, &s, &cx, &cy);
                    dx = g->px - cx; dy = g->py - cy;
                    d2 = dx * dx + dy * dy;
                    if (d2 < r * r && d2 > 0.01f) {
                        float d = sqrtf(d2);
                        float nx = dx / d, ny = dy / d;
                        if (b->one_side &&
                            ny * g->gravity_dir > -0.3f)
                            continue;
                        /* v184: cunhando por baixo com a viga
                         * levantando (so por dentro/encostado),
                         * a face de baixo nao ejeta o jogador
                         * p/ fora -- ele entra empurrando a
                         * viga p/ cima, como no fisico original.
                         * Sem levantamento (forte/fora), colisao
                         * normal e degrau p/ a rampa. */
                        /* v238: poste caido nao vira degrau
                         * na aproximacao devagar da viga
                         * caida (ele subia no poste e era
                         * ejetado p/ cima da rampa antes do
                         * contato que levanta a viga). */
                        if (lv->id == 2 &&
                            strcmp(b->name, "wood2") == 0 &&
                            fabsf(b->angle - b->init_angle) > 45.0f &&
                            g->vy > -20.0f && g->py > 380.0f &&
                            fabsf(g->input_axis) > 0.0f &&
                            fabsf(g->input_axis) <= 0.65f &&
                            g->px > b->x - 220.0f &&
                            g->px < b->x + 120.0f)
                            continue;
                        if (g->py > b->y &&
                            hinge_lift_dir(g, i, b) != 0 &&
                            (ny * g->gravity_dir > 0.3f ||
                             (fabsf(g->input_axis) <= 0.65f &&
                              (b->x - g->px) * g->input_axis > 0.0f)))
                            continue;
                        /* v168 (fases 40/45): face de cima da
                         * cabeca da prensa nao apoia o jogador.
                         * Na 40 ele era ejetado p/ cima da
                         * borda da cabeca ao apertar o botao
                         * embaixo e subia colado nela (elevador
                         * parado no ar no topo, py160); na 45
                         * ficava espremido no bolso entre
                         * cabecas vizinhas (vao ~26 px). Prensa
                         * nao e plataforma: continua matando/
                         * empurrando pela face de baixo e lados,
                         * botao embaixo continua utilizavel. */
                        /* v226 (Lucas fase 8): em cima do
                         * martelo de alavanca apoia e nao
                         * morre; so a prensa (flag16) continua
                         * sem apoiar por cima. */
                        if (b->kind == RB4_BODY_HAMMER &&
                            (b->flag & 16) &&
                            ny * g->gravity_dir < -0.25f)
                            continue;
                        /* v166: prancha do andaime (4/12) e
                         * one-way por baixo: subir pelo X de
                         * dentro e pousar nela (sem degrau
                         * invisivel acima dela). */
                        if (strcmp(b->name, "plane1") == 0 &&
                            b->w > 120.0f && b->h > 120.0f &&
                            lv->id <= 15 &&
                            scaffold_climb_ready(g, b) &&
                            ny * g->gravity_dir > -0.3f)
                            continue;
                        /* v176: degrau na face curta de corpo
                         * dinamico (ponta da viga assentada no
                         * chao, fase 2): a face da ponta
                         * (474..490) prendia o jogador no pe da
                         * rampa empurrando p/ direita e depois
                         * ejetava p/ baixo dela, ate a parede
                         * do penhasco. Face curta com o topo a
                         * ate 42 px acima do pe e degrau: sobe
                         * nela e segue pela superficie. Parede
                         * longa, face alta e contato sem
                         * empurrar nao mudam. */
                        /* v183: empurrando devagar p/ cunhar
                         * por baixo da viga (moeda), o degrau
                         * nao joga o jogador p/ cima da ponta;
                         * empurrando forte sobe a rampa. */
                        /* v184: empurrando devagar p/ cunhar por
                         * baixo da viga, o degrau nao joga o
                         * jogador p/ cima da ponta antes do
                         * contato que levanta a viga (so por
                         * dentro); forte continua subindo. */
                        if (b->dynamic == 2 && b->kind == 0 &&
                            !free_bridge_plank(g, i, b) &&
                            /* v192: braco da manivela nao e
                             * degrau (jogador subia por cima) */
                            !(body_has_gear(g, i) &&
                              fabsf(b->w - b->h) < 20.0f) &&
                            g->gravity_dir > 0.0f && g->grounded &&
                            hinge_lift_dir(g, i, b) == 0 &&
                            !(b->w > b->h * 2.0f &&
                              g->py > b->y &&
                              fabsf(g->input_axis) <= 0.65f) &&
                            g->input_axis * -nx > 0.3f &&
                            cy > g->py &&
                            (x2 - x1) * (x2 - x1) +
                                (y2 - y1) * (y2 - y1) < 80.0f * 80.0f) {
                            float topo = y1 < y2 ? y1 : y2;
                            if (topo >= g->py + r - 42.0f &&
                                topo < g->py + r - 2.0f) {
                                g->py = topo - r + 1.0f;
                                g->grounded = 1;
                                if (g->vy > 0.0f) g->vy = 0.0f;
                                continue;
                            }
                        }
                        /* v226 (Lucas fase 8): martelo de
                         * alavanca (sem flag16) parado nao
                         * machuca; so a pancada caindo
                         * (|ang_vel|>30) ou prensa flag16. */
                        if (b->kind == RB4_BODY_HAMMER &&
                            ((b->flag & 16) ||
                             fabsf(b->ang_vel) > 30.0f) &&
                            ny * g->gravity_dir > 0.25f) {
                            /* Sob a prensa: nao empurra o jogador
                             * para baixo atraves do chao; o dano/
                             * esmagamento abaixo resolve. */
                            g->px += nx * (r - d);
                        } else {
                            g->px += nx * (r - d);
                            g->py += ny * (r - d);
                        }
                        if (ny * g->gravity_dir < -0.5f) {
                            g->grounded = 1;
                            if (g->vy * g->gravity_dir > 0.0f)
                                g->vy = 0.0f;
                            /* v167 (fase 8 paddle): corpo com
                             * motor revolute (paddle/waterMill/
                             * motorPlane/lift) carrega quem esta
                             * em cima pela velocidade da
                             * superficie no contato, como o
                             * atrito do original. Sem isso a pa
                             * girava sob o jogador, ele escorregava
                             * p/ o vao entre pas e o plato do goal
                             * (y537) era inalcancavel. */
                            {
                                Rb4Joint *mj = body_joint_motor(
                                    g, i, RB4_JOINT_REVOLUTE);
                                /* v178 (frente A 1): lift da fase 6
                                 * tem junta prismatica (translada
                                 * na vertical, angulo fixo) e a
                                 * junta revolute com motor e a da
                                 * engrenagem: a "velocidade da
                                 * superficie" inventava -60 px/s
                                 * horizontais e o jogador parado
                                 * migrava ~5 px/s p/ esquerda ate
                                 * cair do lift. Rotor de verdade
                                 * (paddle/waterMill) nao tem
                                 * prismatica. Plat vertical (53)
                                 * idem: quem carrega e o carry
                                 * posicional acima. */
                                if (mj && b->kind == 0 &&
                                    !body_joint(g, i,
                                                RB4_JOINT_PRISMATIC)) {
                                    float om = b->ang_vel *
                                               (float)M_PI / 180.0f;
                                    float vsx = b->vx -
                                                om * (cy - b->y);
                                    float vsy = b->vy +
                                                om * (cx - b->x);
                                    g->px += vsx *
                                             RB4_FIXED_DT * 0.25f;
                                    g->py += vsy *
                                             RB4_FIXED_DT * 0.25f;
                                }
                            }
                        } else if (ny * g->gravity_dir > 0.5f) {
                            if (g->vy * g->gravity_dir < 0.0f)
                                g->vy = 0.0f;
                        }
                        /* v166 (Lucas fase 4: rampa virou
                         * trampolim): restituicao 0 explicita
                         * em face inclinada, igual ao terreno:
                         * remove a componente normal que entra,
                         * queda vira deslizamento, sem quique. */
                        if (ny * g->gravity_dir > -0.5f &&
                            ny * g->gravity_dir < 0.5f &&
                            !(lv->id == 2 &&
                              strcmp(b->name, "wood2") == 0)) {
                            float vn = g->vx * nx + g->vy * ny;
                            if (vn < 0.0f) {
                                g->vx -= vn * nx;
                                g->vy -= vn * ny;
                            }
                        }
                        if (b->dynamic == 2 &&
                            (fabsf(nx) > 0.6f ||
                             (free_bridge_plank(g, i, b) &&
                              fabsf(nx) > 0.2f && g->grounded &&
                              g->input_axis * -nx > 0.3f)) &&
                            b->kind != RB4_BODY_DOOR &&
                            b->kind != RB4_BODY_BUTTON &&
                            !(b->flag & 8) && !(b->flag & 16)) {
                            float push = 160.0f + b->frc * 180.0f;
                            if (free_bridge_plank(g, i, b))
                                push *= 3.0f;
                            /* v165: empurrando corpo dinamico no
                             * chao, jogador acompanha o ritmo dele
                             * (como a caixa) em vez de correr
                             * atraves do corpo tombando. */
                            /* So enquanto o corpo ainda esta
                             * em pe/tombando: ja deitado, o
                             * jogador precisa de impulso para
                             * subir por cima (pe da rampa). */
                            if (g->grounded && !body_has_joint(g, i) &&
                                !(fabsf(b->angle - b->init_angle) >= 45.0f &&
                                  fabsf(b->ang_vel) < 20.0f &&
                                  g->px < b->x)) {
                                float rel = (g->vx - b->vx) * nx;
                                float lhw3, lhh3;
                                body_local_half(b, &lhw3, &lhh3);
                                if (rel < -175.0f) {
                                    /* v166 (Lucas preso fase 2):
                                     * corpo alto tombando nao
                                     * carrega o jogador p/ dentro
                                     * do bolso: teto absoluto. */
                                    if (lhh3 > lhw3 * 1.5f &&
                                        lhh3 > 20.0f)
                                        /* v185: poste leve (video
                                         * original): jogador segue
                                         * por baixo da viga enquanto
                                         * o poste cai, sem ficar
                                         * preso fora dela */
                                        g->vx = -(lv->id == 2 && strcmp(b->name,"wood2")==0 ? 300.0f : 175.0f) * nx;
                                    else
                                        g->vx = b->vx - 175.0f * nx;
                                }
                            }
                            /* v164: corpo alto livre apoiado tomba
                             * ao ser empurrado (momento em torno
                             * da base, altura do contato), em vez
                             * de deslizar em pe ate a parede como
                             * o poste da fase 2. Atrito da base
                             * reduz o deslizamento; a gravidade
                             * completa o tombo (update_bodies). */
                            if (!body_torque_excluded(b) &&
                                !body_has_joint(g, i) && b->grounded) {
                                float lhw, lhh, dev;
                                body_local_half(b, &lhw, &lhh);
                                dev = fabsf(b->angle - b->init_angle);
                                if (lhh > lhw * 1.5f && lhh > 20.0f) {
                                    float base_y = b->y + hh * g->gravity_dir;
                                    float h_push = (base_y - cy) *
                                                   g->gravity_dir;
                                    float i_base = ((2.0f * lhh) * (2.0f * lhh) +
                                                    (2.0f * lhw) * (2.0f * lhw)) / 3.0f;
                                    /* Ja tombando: contato desliza,
                                     * empurrao nao vira arremesso. */
                                    float fator = dev >= 45.0f &&
                                            fabsf(b->ang_vel) < 20.0f
                                        ? 0.0f
                                        : (dev > 20.0f ? 0.15f : 1.0f);
                                    if (h_push < 0.0f) h_push = 0.0f;
                                    if (h_push > 2.0f * lhh) h_push = 2.0f * lhh;
                                    /* v236 (Lucas fase 4: plataforma
                                     * que segura a caixa nao cai, e
                                     * arrastada p/ tras): a perna
                                     * (wood2, ~100 px) e empurrada
                                     * bem embaixo, h_push ~0 e o
                                     * torque de tombo zerava -- ela
                                     * deslizava em pe arrastando a
                                     * prancha nivelada. Piso de
                                     * altura efetiva nela: tomba e
                                     * a plataforma cai natural. */
                                    if (lv->id == 4 &&
                                        strcmp(b->name,
                                               "wood2") == 0 &&
                                        h_push < 30.0f)
                                        h_push = 30.0f;
                                    /* v186 (Lucas: "a viga saiu
                                     * voando e nao esta caindo"):
                                     * poste leve TOMBA (torque
                                     * 2,5x, deslizamento moderado
                                     * 1,0x) em vez de deslizar em
                                     * pe sustentando a viga ate a
                                     * moeda (v185: 6,0x) e sair
                                     * voando pelo penhasco. A viga
                                     * cai e assenta como rampa
                                     * enquanto o jogador entra
                                     * por baixo, como no original. */
                                    { float leve = (lv->id == 2 &&
                                        strcmp(b->name,"wood2")==0)
                                        ? 1.0f : 0.0f;
                                      float tfac = leve ? 2.5f :
                                        (lv->id == 4 &&
                                         strcmp(b->name,
                                                "wood2") == 0)
                                            ? 1.6f : 1.0f;
                                      b->ang_vel += -nx * push *
                                        tfac * fator *
                                        h_push / i_base * 57.2958f *
                                        RB4_FIXED_DT * g->gravity_dir;
                                      push *= (leve ? 1.0f : 0.35f) *
                                              fator; }
                                }
                            }
                            /* v165: corpo alto ja deitado e
                             * empurravel de verdade (sair do
                             * bolso sob a viga da fase 2). */
                            if (!body_torque_excluded(b) &&
                                !body_has_joint(g, i)) {
                                float lhw2, lhh2, dev3;
                                body_local_half(b, &lhw2, &lhh2);
                                dev3 = fabsf(b->angle -
                                             b->init_angle);
                                while (dev3 > 180.0f) dev3 -= 360.0f;
                                /* So empurrando de volta (sair
                                 * do bolso); chegando pelo pe da
                                 * rampa o jogador sobe por cima
                                 * do poste deitado como na v164. */
                                if (lhh2 > lhw2 * 1.5f &&
                                    fabsf(dev3) >= 45.0f)
                                    push *= 4.0f;
                            }
                            /* v166 (Lucas fase 8: empurrar a
                             * prancha p/ virar ponte): empurrao
                             * em corpo com dobradica gera torque
                             * na dobradica (antes so vx, anulado
                             * pela junta; centroide sobre a
                             * ancora = torque gravitacional 0). */
                            {
                                float alx, aly, clx, cly;
                                /* v192: manivela com gear (cruz
                                 * fase 9, centroide na ancora)
                                 * tambem recebe torque de
                                 * empurrao, ganho menor. */
                                int manivela = 0;
                                if (g->grounded &&
                                    body_has_gear(g, i) &&
                                    body_revolute_anchor_any(
                                        g, i, &alx, &aly)) {
                                    /* so a cruz (quadrada, bracos
                                     * em volta da ancora); a
                                     * plataforma larga da outra
                                     * ponta da gear nao recebe
                                     * torque direto. Centroide nao
                                     * serve: verts e so o 1o braco. */
                                    manivela =
                                        fabsf(b->w - b->h) < 20.0f;
                                }
                                /* v226: alavanca wood2 da fase 8
                                 * recebe torque tambem no ar
                                 * (pular contra ela nao empurrava
                                 * nada) e com ganho maior. */
                                if ((g->grounded ||
                                     (strcmp(b->name, "wood2") == 0 &&
                                      lever_hammer_body(g))) &&
                                    (body_gravity_torque(g, i, b,
                                                        &alx, &aly,
                                                        &clx, &cly) ||
                                     manivela)) {
                                    float axw, ayw, h_push, i_base;
                                    float lhw4, lhh4;
                                    body_anchor_world(b, alx, aly,
                                                      &axw, &ayw);
                                    body_local_half(b, &lhw4, &lhh4);
                                    h_push = (ayw - cy) *
                                             g->gravity_dir;
                                    if (h_push < 0.0f) h_push = 0.0f;
                                    i_base = ((2.0f*lhh4)*(2.0f*lhh4) +
                                              (2.0f*lhw4)*(2.0f*lhw4)) / 3.0f;
                                    if (manivela) {
                                        /* jogador acompanha a
                                         * ponta do braco, sem
                                         * passar por cima */
                                        if (g->vx * -nx > 60.0f)
                                            g->vx = -nx * 60.0f;
                                        if (b->ang_vel > 90.0f)
                                            b->ang_vel = 90.0f;
                                        if (b->ang_vel < -90.0f)
                                            b->ang_vel = -90.0f;
                                    }
                                    if (i_base > 1.0f)
                                        b->ang_vel += -nx * push *
                                            (manivela ? 0.7f :
                                             (strcmp(b->name,
                                                     "wood2") == 0 &&
                                              lever_hammer_body(g))
                                                 ? 14.0f : 8.0f) *
                                            h_push / i_base * 57.2958f *
                                            RB4_FIXED_DT *
                                            g->gravity_dir;
                                }
                            }
                            if (body_wall_ahead(g, b,
                                    -nx > 0.0f ? 1.0f : -1.0f))
                                b->vx = 0.0f;
                            else if (b->kind == RB4_BODY_CRATE &&
                                     crate_wheel_count(g, i) >= 2) {
                                /* v192 (Lucas img3/img4: cargo
                                 * preso na rampa fase 8 e creep
                                 * por dentro fase 6): servo do
                                 * conjunto cargo+rodas em contato
                                 * de empurrao -- vx vai p/
                                 * eixo*95 px/s com aceleracao
                                 * 900 px/s2 (vence a gravidade
                                 * tangencial da rampa de 26 graus,
                                 * ~790, abaixo do teto 150).
                                 * Rodas ligadas recebem o mesmo
                                 * servo. Soltou, rola livre. */
                                float dir = -nx > 0.0f ? 1.0f : -1.0f;
                                float alvo = dir * 95.0f *
                                    (fabsf(g->input_axis) > 0.3f
                                         ? fabsf(g->input_axis)
                                         : 0.3f);
                                float passo = 900.0f * RB4_FIXED_DT;
                                int wi;
                                if (b->vx < alvo - passo)
                                    b->vx += passo;
                                else if (b->vx > alvo + passo)
                                    b->vx -= passo;
                                else b->vx = alvo;
                                for (wi = 0; wi < lv->body_count;
                                     wi++) {
                                    Rb4Body *w = &lv->bodies[wi];
                                    if (w->kind != RB4_BODY_WHEEL ||
                                        !bodies_linked(g, i, wi))
                                        continue;
                                    if (w->vx < alvo - passo)
                                        w->vx += passo;
                                    else if (w->vx > alvo + passo)
                                        w->vx -= passo;
                                    else w->vx = alvo;
                                }
                            } else
                                b->vx += -nx * push * RB4_FIXED_DT;
                            /* v170 (fase 13): carrinho caixa+rodas
                             * com teto de empurrao em contato de
                             * 150 px/s, como a caixa solta (antes
                             * sem teto: sonda 530,8 px/s). So em
                             * contato de empurrao; soltando, o
                             * atrito normal resolve. Escopo so o
                             * box1 da 13: andaime 4/12 e tirolesa
                             * 10 sao roteirizados e nao mudam. */
                            push_cap(g, b); /* v178 */
                        }
                        if (b->kind == RB4_BODY_HAMMER &&
                            ny * g->gravity_dir > 0.25f) {
                            /* Sob a prensa descendo, encurralado
                             * no chao: esmagado (morte). Sem
                             * chao embaixo, so dano/empurrao. */
                            {
                                float surf;
                                int apoiado = g->grounded ||
                                    (rb4_terrain_surface_y(
                                         g, g->px, g->py,
                                         lv->height + 400.0f,
                                         &surf) &&
                                     (surf - (g->py +
                                              r * g->gravity_dir)) *
                                             g->gravity_dir <
                                         20.0f);
                                if (b->vy * g->gravity_dir > 120.0f &&
                                    apoiado) {
                                    /* v82: janela de spawn/respawn nao e
                                     * cancelada pelo esmagamento. */
                                    if (g->spawn_invuln_t <= 0.0f) {
                                        g->invuln_t = 0.0f;
                                        /* v196 (Lucas): esmagado
                                         * vira anjo, igual a
                                         * serra, p/ os 8
                                         * personagens. */
                                        instant_death_kind(g,
                                            RB4_DEATH_SAW,
                                            g->px, g->py);
                                    }
                                }
                                else
                                    damage_player(g,
                                        g->px < b->x ? -1.0f : 1.0f);
                            }
                            if (g->state != RB4_STATE_JOGANDO) return;
                        }
                    }
                }
            }
        }
        /* v226: zona centro-sob e da prensa flag16; no
         * martelo de alavanca ela matava em cima/ao lado
         * da cabeca caida (bbox do pivo). */
        if (b->kind == RB4_BODY_HAMMER && (b->flag & 16) &&
            fabsf(g->px - b->x) < hw &&
            (g->py - b->y) * g->gravity_dir > hh * 0.5f &&
            (g->py - b->y) * g->gravity_dir < hh + r) {
            /* Centro sob a cabeca da prensa quase no fundo, com
             * chao logo abaixo: esmagado. Sem isto o jogador
             * espremido entre duas prensas era ejetado p/ um
             * bolso na parede e ficava preso (softlock fase 45).
             * Invulnerabilidade de respawn (1,0s) protege no
             * inicio; a de dano (1,5s) nao salva do esmagamento. */
            float surf;
            float bottom = b->y + hh * g->gravity_dir;
            if (rb4_terrain_surface_y(g, g->px, g->py,
                                      lv->height + 400.0f, &surf) &&
                (surf - (g->py + r * g->gravity_dir)) *
                        g->gravity_dir < 60.0f &&
                (surf - bottom) * g->gravity_dir < 70.0f &&
                (surf - bottom) * g->gravity_dir > -20.0f) {
                /* v82: janela de spawn/respawn nao e
                 * cancelada pelo esmagamento. */
                if (g->spawn_invuln_t <= 0.0f) {
                    g->invuln_t = 0.0f;
                    /* v196 (Lucas): esmagado vira anjo. */
                    instant_death_kind(g, RB4_DEATH_SAW,
                                       g->px, g->py);
                }
                if (g->state != RB4_STATE_JOGANDO) return;
            }
        }
        if (point_in_body_g(g, b, g->px, g->py)) {
            if (b->kind == RB4_BODY_HAMMER &&
                ((b->flag & 16) ||
                 fabsf(b->ang_vel) > 30.0f)) {
                /* Centro dentro da prensa com chao logo abaixo:
                 * esmagado (mesmo com a prensa ja no fundo, vy=0;
                 * senao o jogador fica entalado na parede). Sem
                 * chao perto, so dano e ejecao pela borda mais
                 * proxima (abaixo), sem teleporte lateral. */
                float surf;
                int apoiado = g->grounded ||
                    (rb4_terrain_surface_y(g, g->px, g->py,
                                           lv->height + 400.0f,
                                           &surf) &&
                     (surf - (g->py + r * g->gravity_dir)) *
                             g->gravity_dir < 60.0f);
                if (apoiado) {
                    /* v82: janela de spawn/respawn nao e
                     * cancelada pelo esmagamento. */
                    if (g->spawn_invuln_t <= 0.0f) {
                        g->invuln_t = 0.0f;
                        /* v196 (Lucas): esmagado vira anjo. */
                        instant_death_kind(g, RB4_DEATH_SAW,
                                           g->px, g->py);
                    }
                }
                else
                    damage_player(g, g->px < b->x ? -1.0f : 1.0f);
                if (g->state != RB4_STATE_JOGANDO) return;
            }
            {
                float best = 1e18f, bx = g->px, by = g->py;
                for (pi = 0; pi < np; pi++) {
                    int nv;
                    const float (*v)[2] =
                        body_poly_verts(g, b, pi, &nv);
                    for (j = 0; j < nv; j++) {
                        float x1, y1, x2, y2, cx, cy, dx, dy, d2;
                        Rb4Segment sg;
                        poly_world_vert(b, v, j, &x1, &y1);
                        poly_world_vert(b, v, (j + 1) % nv, &x2, &y2);
                        memset(&sg, 0, sizeof(sg));
                        sg.x1 = x1; sg.y1 = y1;
                        sg.x2 = x2; sg.y2 = y2;
                        closest_on_segment(g->px, g->py, &sg,
                                           &cx, &cy);
                        dx = g->px - cx; dy = g->py - cy;
                        d2 = dx * dx + dy * dy;
                        if (d2 < best) { best = d2; bx = cx; by = cy; }
                    }
                }
                if (best < 1e17f) {
                    float dx = bx - g->px, dy = by - g->py;
                    float d = sqrtf(dx * dx + dy * dy);
                    /* v168 (fase 40): centro dentro da cabeca
                     * da prensa nao e ejetado p/ cima (era o
                     * elevador/entalo a py~188, vy>400 sem
                     * descer): cai atraves da cabeca ate o
                     * botao/chao. Esmagamento com chao embaixo
                     * ja foi resolvido acima. */
                    if (d > 0.01f &&
                        !(b->kind == RB4_BODY_HAMMER &&
                          (b->flag & 16) &&
                          dy * g->gravity_dir < -2.0f)) {
                        g->px = bx + dx / d * r * 0.5f;
                        g->py = by + dy / d * r * 0.5f;
                        if (dy * g->gravity_dir < -2.0f) {
                            g->grounded = 1;
                            if (g->vy * g->gravity_dir > 0.0f)
                                g->vy = 0.0f;
                        }
                    }
                }
            }
        }
    }
}

/* ---- laser: feixe atual, bloqueado por terreno/objeto ---- */
static float ray_seg_t(float x, float y, float dx, float dy,
                       float x1, float y1, float x2, float y2)
{
    float ex = x2 - x1, ey = y2 - y1;
    float den = dx * ey - dy * ex;
    float t, u;
    if (fabsf(den) < 0.0001f) return -1.0f;
    t = ((x1 - x) * ey - (y1 - y) * ex) / den;
    u = ((x1 - x) * dy - (y1 - y) * dx) / den;
    if (t > 0.001f && u >= 0.0f && u <= 1.0f) return t;
    return -1.0f;
}
/* Preenche (x1,y1)-(x2,y2) do feixe; retorna 1 se ligado. */
static int laser_beam(Rb4Game *g, Rb4Sensor *s,
                      float *ox1, float *oy1, float *ox2, float *oy2)
{
    Rb4Level *lv = &g->level;
    float x1, y1, x2, y2, dx, dy, len, best = 1.0f;
    int i, j, pi;
    if (!sensor_on(g, s)) return 0;
    if (s->aux > 0.5f) {
        x1 = s->x; y1 = s->y; x2 = s->x2; y2 = s->y2;
    } else {
        /* v101: convencao dos dados originais (0=baixo,
         * -90=direita), nao 0=direita: dir=(-sin,cos). Origem
         * deslocada 36px (boca da torreta), senao o segmento do
         * teto sobre o sensor cortava o feixe em ~0px. */
        float ang = s->angle * (float)M_PI / 180.0f;
        float reach = s->power > 0.0f ? s->power : 510.0f;
        float dirx = -sinf(ang), diry = cosf(ang);
        x1 = s->x + dirx * 36.0f; y1 = s->y + diry * 36.0f;
        x2 = x1 + dirx * (reach - 36.0f);
        y2 = y1 + diry * (reach - 36.0f);
    }
    dx = x2 - x1; dy = y2 - y1;
    len = sqrtf(dx * dx + dy * dy);
    if (len < 0.001f) return 0;
    /* Bloqueio: terreno, corpos, caixas e pedras encurtam. */
    for (i = 0; i < lv->segment_count; i++) {
        const Rb4Segment *sg = &lv->segments[i];
        float t;
        if (fabsf(sg->x1 - x1) > len + 80.0f &&
            fabsf(sg->x2 - x1) > len + 80.0f)
            continue;
        /* v105: rejeicao por y/bbox do feixe tambem. */
        if ((sg->y1 < y1 - len - 80.0f && sg->y2 < y1 - len - 80.0f) ||
            (sg->y1 > y1 + len + 80.0f && sg->y2 > y1 + len + 80.0f) ||
            (sg->x1 < (x1 < x2 ? x1 : x2) - 80.0f &&
             sg->x2 < (x1 < x2 ? x1 : x2) - 80.0f) ||
            (sg->x1 > (x1 > x2 ? x1 : x2) + 80.0f &&
             sg->x2 > (x1 > x2 ? x1 : x2) + 80.0f) ||
            (sg->y1 < (y1 < y2 ? y1 : y2) - 80.0f &&
             sg->y2 < (y1 < y2 ? y1 : y2) - 80.0f) ||
            (sg->y1 > (y1 > y2 ? y1 : y2) + 80.0f &&
             sg->y2 > (y1 > y2 ? y1 : y2) + 80.0f))
            continue;
        t = ray_seg_t(x1, y1, dx, dy, sg->x1, sg->y1, sg->x2, sg->y2);
        if (t > 0.0f && t < best) best = t;
    }
    for (i = 0; i < lv->body_count; i++) {
        Rb4Body *b = &lv->bodies[i];
        float hw, hh;
        int np;
        if (b->sensor || b->cat == 0) continue;
        if (b->kind == RB4_BODY_DOOR && v71_door_open(g, b)) continue;
        body_half_g(g, b, &hw, &hh);
        if (fabsf(b->x - x1) > len + hw || fabsf(b->y - y1) > len + hh)
            continue;
        if (b->radius > 0.0f) {
            float fx = x1 - b->x, fy = y1 - b->y;
            float qa = dx * dx + dy * dy;
            float qb = 2.0f * (fx * dx + fy * dy);
            float qc = fx * fx + fy * fy - b->radius * b->radius;
            float disc = qb * qb - 4.0f * qa * qc;
            if (disc >= 0.0f && qa > 0.0f) {
                float t = (-qb - sqrtf(disc)) / (2.0f * qa);
                if (t > 0.001f && t < best) best = t;
            }
            continue;
        }
        np = body_poly_total(g, b);
        for (pi = 0; pi < np; pi++) {
            int nv;
            const float (*v)[2] = body_poly_verts(g, b, pi, &nv);
            for (j = 0; j < nv; j++) {
                float ex1, ey1, ex2, ey2, t;
                poly_world_vert(b, v, j, &ex1, &ey1);
                poly_world_vert(b, v, (j + 1) % nv, &ex2, &ey2);
                t = ray_seg_t(x1, y1, dx, dy, ex1, ey1, ex2, ey2);
                if (t > 0.0f && t < best) best = t;
            }
        }
    }
    for (i = 0; i < lv->crate_count; i++) {
        Rb4Crate *c = &lv->crates[i];
        float t;
        t = ray_seg_t(x1, y1, dx, dy, c->x, c->y, c->x + c->w, c->y);
        if (t > 0.0f && t < best) best = t;
        t = ray_seg_t(x1, y1, dx, dy, c->x, c->y + c->h,
                      c->x + c->w, c->y + c->h);
        if (t > 0.0f && t < best) best = t;
        t = ray_seg_t(x1, y1, dx, dy, c->x, c->y, c->x, c->y + c->h);
        if (t > 0.0f && t < best) best = t;
        t = ray_seg_t(x1, y1, dx, dy, c->x + c->w, c->y,
                      c->x + c->w, c->y + c->h);
        if (t > 0.0f && t < best) best = t;
    }
    for (i = 0; i < lv->special_count; i++) {
        Rb4Special *sp = &lv->specials[i];
        float fx, fy, qa, qb, qc, disc;
        if (sp->type != RB4_SPECIAL_BOULDER) continue;
        fx = x1 - sp->x; fy = y1 - sp->y;
        qa = dx * dx + dy * dy;
        qb = 2.0f * (fx * dx + fy * dy);
        qc = fx * fx + fy * fy - sp->r * sp->r;
        disc = qb * qb - 4.0f * qa * qc;
        if (disc >= 0.0f && qa > 0.0f) {
            float t = (-qb - sqrtf(disc)) / (2.0f * qa);
            if (t > 0.001f && t < best) best = t;
        }
    }
    *ox1 = x1; *oy1 = y1;
    *ox2 = x1 + dx * best; *oy2 = y1 + dy * best;
    return 1;
}

static void spawn_projectile_ex(Rb4Game *g, float x, float y,
                                float vx, float vy, int kind,
                                float radius, float gravity)
{
    int i;
    for (i = 0; i < RB4_MAX_PROJECTILES; i++) {
        if (!g->projectiles[i].alive) {
            g->projectiles[i].x = x; g->projectiles[i].y = y;
            g->projectiles[i].vx = vx; g->projectiles[i].vy = vy;
            g->projectiles[i].alive = 1; g->projectiles[i].t = 0.0f;
            g->projectiles[i].from_enemy = 1;
            g->projectiles[i].kind = kind;
            g->projectiles[i].radius = radius;
            g->projectiles[i].gravity = gravity;
            g->projectiles[i].terrain_grace = 0.0f;
            return;
        }
    }
}
static void spawn_projectile(Rb4Game *g, float x, float y,
                             float vx, float vy)
{
    int i;
    spawn_projectile_ex(g, x, y, vx, vy, 0, 10.0f, 0.0f);
    /* v133 (P1): emissores do mundo 5 ficam atras da borda
     * da caverna (nascimento a ~22 px da parede, raio 10):
     * sem carencia o tiro morria em 1 quadro e os emissores
     * 71-75 eram inofensivos. 0,12 s a 430 px/s = 52 px,
     * atravessa a borda e volta a colidir com o terreno. */
    for (i = 0; i < RB4_MAX_PROJECTILES; i++)
        if (g->projectiles[i].alive && g->projectiles[i].t == 0.0f &&
            g->projectiles[i].x == x && g->projectiles[i].y == y)
            g->projectiles[i].terrain_grace = 0.12f;
}

/* Dentro do sensor: poligono exato (sensorPolys) se existir,
 * senao o retangulo legado. */
static int sensor_inside(Rb4Game *g, Rb4Sensor *s, float shrink)
{
    float r = g->level.player_radius * shrink;
    int i;
    if (s->poly_first >= 0 && s->poly_count > 0) {
        for (i = 0; i < s->poly_count; i++) {
            Rb4SensorPoly *p = &g->level.sensor_polys[s->poly_first + i];
            int j, inside = 0;
            if (p->sensor != (int)(s - g->level.sensors)) continue;
            /* v127/v146: rejeicao por bbox pre-calculada */
            if (g->px < p->mnx - r || g->px > p->mxx + r ||
                g->py < p->mny - r || g->py > p->mxy + r) continue;
            for (j = 0; j < p->nv; j++) {
                float x1 = p->v[j][0], y1 = p->v[j][1];
                float x2 = p->v[(j + 1) % p->nv][0];
                float y2 = p->v[(j + 1) % p->nv][1];
                Rb4Segment sg;
                float qx, qy, dx, dy;
                if ((y1 > g->py) != (y2 > g->py) &&
                    g->px < (x2 - x1) * (g->py - y1) / (y2 - y1) + x1)
                    inside = !inside;
                memset(&sg, 0, sizeof(sg));
                sg.x1 = x1; sg.y1 = y1; sg.x2 = x2; sg.y2 = y2;
                closest_on_segment(g->px, g->py, &sg, &qx, &qy);
                dx = g->px - qx; dy = g->py - qy;
                if (dx * dx + dy * dy < r * r) return 1;
            }
            if (inside) return 1;
        }
        return 0;
    }
    return circle_rect_overlap(g->px, g->py, r, s->x, s->y, s->w, s->h);
}

static void update_sensors(Rb4Game *g, const Rb4Input *in, float dt)
{
    Rb4Level *lv = &g->level;
    float r = lv->player_radius;
    int i;
    if (g->stairs_drop_t > 0.0f) g->stairs_drop_t -= dt; /* v110 */
    g->stairs_hold = 0; /* v168: recomputado abaixo, vale p/ o proximo quadro */
    for (i = 0; i < lv->sensor_count; i++) {
        Rb4Sensor *s = &lv->sensors[i];
        /* v126: inside so nos kinds que usam (emissor/laser/
         * triangulo pagavam loop de arestas a toa) */
        int inside = (s->kind == RB4_SENSOR_THORN ||
                      s->kind == RB4_SENSOR_WATER ||
                      s->kind == RB4_SENSOR_PRECIPICE ||
                      s->kind == RB4_SENSOR_GRAV ||
                      s->kind == RB4_SENSOR_SPEED ||
                      s->kind == RB4_SENSOR_KEY ||
                      s->kind == RB4_SENSOR_TELEPORT ||
                      s->kind == RB4_SENSOR_STAIRS)
                         ? sensor_inside(g, s, 0.85f) : 0;
        s->t += dt;
        switch (s->kind) {
        case RB4_SENSOR_THORN:
            /* v105: shrink menor contido no maior. */
            if (inside && sensor_inside(g, s, 0.72f)) {
                damage_player(g,
                    g->px < s->x + s->w * 0.5f ? -1.0f : 1.0f);
                /* v139: dano fatal encerra o passo. */
                if (g->state != RB4_STATE_JOGANDO) return;
            }
            break;
        case RB4_SENSOR_WATER:
            /* v242 (Lucas): cair na agua perde 1 vida e volta ao checkpoint,
             * apos a animacao de afogar (v75). */
            /* v139: janela segura de spawn/respawn. */
            /* v167: apoiado nao afoga (fases 9/12: caixa/
             * plataforma mergulha sob a superficie e o
             * jogador em cima, grounded, morria pelo overlap
             * do circulo; lago intransponivel). Cair sem
             * apoio continua afogando. */
            if (inside && sensor_inside(g, s, 0.75f) &&
                g->drown_t <= 0.0f && g->spawn_invuln_t <= 0.0f &&
                !water_support_safe(g, s->y - 18.0f)) {
                g->drown_t = 0.65f; /* v82: sem nadar */
                g->saw_near = 0.0f; /* v193 */
                g->conveyor_near = 0.0f;
                g->abyss_face = 0;
                g->death_kind = RB4_DEATH_WATER;
                ensure_sprite(g, "rb4-morte-agua-0", 120, 120);
                g->drown_surface_y = s->y - 18.0f; /* v155: s->y e topo+18; superficie real */
                g->audio_events |= RB4_SFX_WATER | RB4_SFX_DROWN;
            }
            break;
        case RB4_SENSOR_PRECIPICE:
            /* v165 (Lucas): so morre a ~90% da profundidade
             * do abismo, nao a ~30% da queda. v170: limiar
             * espelhado nas faixas do teto (54/56): caindo
             * para cima (gravidade invertida), 90% do caminho
             * e perto do topo da faixa (y + 0,10h); antes a
             * morte era imediata ao tocar a faixa. */
            if (inside && g->state == RB4_STATE_JOGANDO &&
                (g->gravity_dir > 0.0f
                     ? g->py >= s->y + s->h * 0.90f
                     : g->py <= s->y + s->h * 0.10f))
                instant_death_kind(g, RB4_DEATH_ABYSS, g->px, g->py);
            break;
        case RB4_SENSOR_GRAV:
            if (inside && !s->state) {
                int j, ja = 0;
                for (j = 0; j < lv->sensor_count; j++)
                    if (j != i && lv->sensors[j].kind == s->kind &&
                        lv->sensors[j].state) ja = 1;
                s->state = 1;
                if (!ja) g->audio_events |= RB4_SFX_GRAVITY;
                g->gravity_dir = s->dir < 0.0f ? -1.0f : 1.0f;
                g->grounded = 0;
            } else if (!inside) s->state = 0;
            break;
        case RB4_SENSOR_SPEED:
            if (inside && !s->state) {
                int j, ja = 0;
                for (j = 0; j < lv->sensor_count; j++)
                    if (j != i && lv->sensors[j].kind == s->kind &&
                        lv->sensors[j].state) ja = 1;
                s->state = 1;
                if (!ja) g->audio_events |= RB4_SFX_SPEED;
            } else if (!inside) s->state = 0;
            if (inside) {
                float spd = s->power > 0.0f ? s->power : 900.0f;
                /* v167 (mundo 4 lunar): gravidade metade dobra
                 * a altura do speedUp vertical (power 1425:
                 * ~1128 vs ~564 px) e as fases 53/54 matavam
                 * sem escapatória. Escala sqrt(0,5) preserva
                 * altura e alcance originais; horizontal puro
                 * nao muda. Pulo do jogador segue lunar 2x. */
                /* v191: sqrt(0,5) so na componente vertical;
                 * a horizontal do speedUp diagonal nao perde
                 * mais 29% no lunar. */
                g->vx = s->vx * spd;
                if (fabsf(s->vy) > 0.05f)
                    g->vy = s->vy * spd *
                            (lv->world == 4 ? 0.70710678f : 1.0f);
                else if (g->vy * g->gravity_dir > 0.0f)
                    g->vy *= 0.4f;
            }
            break;
        case RB4_SENSOR_KEY:
            if (inside && !s->taken) {
                s->taken = 1; g->keys_have++;
                if (s->id >= 0 && s->id < 16) g->keys_by_id[s->id]++;
                if (s->id == 10) g->keys_gold++;
                else g->keys_regular++;
                g->audio_events |= RB4_SFX_KEY;
            }
            break;
        case RB4_SENSOR_TELEPORT:
            /* winTeleport e a saida da fase (sem teleporte). */
            if (inside && g->state == RB4_STATE_JOGANDO &&
                (!lv->boss.present || lv->boss.defeated)) {
                g->audio_events |= RB4_SFX_TELEPORT;
                finish_level(g);
            }
            break;
        case RB4_SENSOR_STAIRS:
            /* v110: no topo da escada o jogador fica fora do
             * sensor (fundo da bola = topo do sensor, 67/71/
             * 74) e segurar baixo nao reentrava. Zona de
             * reentrada logo acima do sensor + janela para
             * atravessar a plataforma do topo descendo. */
            if (!inside && in->down_held && g->gravity_dir > 0.0f &&
                g->px >= s->x - 12.0f &&
                g->px <= s->x + s->w + 12.0f &&
                g->py + r > s->y - 24.0f && g->py < s->y + 12.0f) {
                inside = 1;
                g->stairs_drop_t = 0.6f;
                g->stairs_drop_x0 = s->x - 48.0f;
                g->stairs_drop_x1 = s->x + s->w + 48.0f;
                g->stairs_drop_y = s->y;
            } else if (inside && in->down_held &&
                       g->gravity_dir > 0.0f &&
                       g->py < s->y + 80.0f &&
                       g->px >= s->x - 48.0f &&
                       g->px <= s->x + s->w + 48.0f &&
                       g->stairs_drop_t > 0.0f) {
                g->stairs_drop_t = 0.6f; /* ainda atravessando */
            }
            /* v111: som so subindo/descendo, nao ao entrar no
             * sensor (cair pelo vao ou ser empurrado para
             * dentro tocava escada sem subir: sonda na 75). */
            { int climbing = inside &&
                      (in->up_held || in->down_held ||
                       in->jump_held);
              /* v112: sempre respeita 1,1s; oscilar no
               * topo alternava climbing e repetia 2,6x/s. */
              if (climbing && s->t > 1.1f) {
                  /* v107: escada longa nao fica muda apos 1,1s */
                  g->audio_events |= RB4_SFX_STAIRS; s->t = 0.0f;
              }
              s->stairs_climbing = climbing;
            }
            /* v167: zona do topo segurando cima (simetrica a
             * reentrada descendo): sem ela o jogador saia do
             * sensor, caia de volta e hoverava no topo sem
             * pousar (67/70/75; na 75 acima da arena). */
            if (!inside && in->up_held && g->gravity_dir > 0.0f &&
                g->px >= s->x - 12.0f &&
                g->px <= s->x + s->w + 12.0f &&
                g->py + r > s->y - 16.0f &&
                g->py + r < s->y + 36.0f)
                inside = 1;
            s->state = inside;
            if (inside) {
                int subindo = in->up_held || in->up_pressed ||
                              in->jump_held;
                int descendo = in->down_held || in->down_pressed;
                /* v167: clamp no topo -- pes na superficie do
                 * topo, pousa e pode sair de lado p/ a
                 * plataforma, em vez de hover infinito. */
                if (subindo && g->gravity_dir > 0.0f &&
                    g->py + r <= s->y + 6.0f) {
                    g->py = s->y - r;
                    g->vy = 0.0f;
                } else if (subindo)
                    g->vy = -290.0f * g->gravity_dir;
                else if (descendo)
                    g->vy = 290.0f * g->gravity_dir;
                else {
                    /* v168: parar no meio afundava ~30 px/s ate
                     * o fundo (vy*=0,5 nao vencia a gravidade
                     * reaplicada nos subpassos). Segurando na
                     * escada sem cima/baixo: vy=0 e sem
                     * gravidade no proximo quadro. Subir,
                     * descer e sair de lado intactos. */
                    g->vy = 0.0f;
                    g->stairs_hold = 1;
                }
                /* v167: subindo/descendo sem eixo, centra no
                 * poco (descida longa da 68: o canto da boca
                 * ejetava o jogador p/ fora do sensor e virava
                 * queda livre vy~1080 ao lado do poco). Com
                 * eixo, sair de lado continua livre. */
                if ((subindo || descendo) && in->axis == 0.0f &&
                    g->gravity_dir > 0.0f) {
                    float centro = s->x + s->w * 0.5f;
                    float dx = centro - g->px;
                    float passo = 260.0f * dt;
                    if (dx > passo) dx = passo;
                    else if (dx < -passo) dx = -passo;
                    g->px += dx;
                    g->vx *= 0.5f;
                }
                g->grounded = 1;
            }
            break;
        case RB4_SENSOR_EMITTER: {
            float period = s->period > 0.2f ? s->period : 2.2f;
            int fire = 0;
            /* v110: gate de som pelo retangulo visivel (o
             * gate 700x450 deixava o emissor fora da tela da
             * 73 atirar 381/min no spawn). */
            float ecx = s->x + s->w * 0.5f;
            float ecy = s->y + s->h * 0.5f;
            /* v117: gate pelo recorte visivel do zoom +12%
             * (1142,9x642,9 centrado), nao pela tela cheia. */
            int visivel = sfx_visivel(g, ecx, ecy);
            /* v101: boss5_triangle na borda da janela de aviso
             * (0,6s antes do tiro), so na arena da 75 e perto. */
            /* v111: emissor burst (73/74) tem 3 timeouts nos
             * dados originais (to_0=period, to1, to2): ciclo de
             * intervalos [period, to1, to2] entre tiros. Antes
             * to1/to2 nunca eram lidos e a rajada era 3 tiros a
             * cada 0,16 s repetindo a cada period (73: 978/min
             * contra ~408 do original; 74: 765 contra ~132). */
            { int burst_mode = s->burst > 1 &&
                               (s->to1 > 0.0f || s->to2 > 0.0f);
              float gaps[3];
              gaps[0] = period;
              gaps[1] = s->to1 > 0.0f ? s->to1 : period;
              gaps[2] = s->to2 > 0.0f ? s->to2 : period;
              { /* v107: aviso sonoro tambem em 71-74 */
                float gap_atual = burst_mode && s->state
                    ? gaps[(s->burst_idx + 2) % 3] : period;
                float falta = !s->state ? s->delay - s->t
                              : burst_mode ? s->burst_t - dt
                                           : period - s->t;
                /* v110: limiar proporcional ao intervalo. */
                float aviso = gap_atual * 0.35f < 0.6f
                                  ? gap_atual * 0.35f : 0.6f;
                /* v140: triangulo (som e desenho) so no
                 * chefe 75; nos emissores 71-74 o video nao
                 * mostra aviso e o tom virava continuo. */
                if (lv->id == 75 && falta <= aviso &&
                    falta + dt > aviso && visivel)
                    g->audio_events |= RB4_SFX_TRIANGLE;
              }
              if (burst_mode) {
                if (!s->state) {
                    if (s->t >= s->delay) {
                        fire = 1; s->state = 1; s->t = 0.0f;
                        s->burst_t = gaps[0];
                        s->burst_idx = 1;
                    }
                } else {
                    s->burst_t -= dt;
                    if (s->burst_t <= 0.0f) {
                        fire = 1;
                        s->burst_t = gaps[s->burst_idx % 3];
                        s->burst_idx = (s->burst_idx + 1) % 3;
                    }
                }
              } else if (s->burst_left > 0) {
                s->burst_t -= dt;
                if (s->burst_t <= 0.0f) {
                    fire = 1;
                    s->burst_left--;
                    s->burst_t = 0.16f;
                }
              } else if (!s->state) {
                if (s->t >= s->delay) {
                    fire = 1; s->state = 1; s->t = 0.0f;
                    s->burst_left = s->burst > 1 ? s->burst - 1 : 0;
                    s->burst_t = 0.16f;
                }
              } else if (s->t >= period) {
                fire = 1; s->t = 0.0f;
                s->burst_left = s->burst > 1 ? s->burst - 1 : 0;
                s->burst_t = 0.16f;
              }
            }
            if (fire) {
                float cx = s->x + s->w * 0.5f;
                float cy = s->y + s->h * 0.5f;
                float spd = s->power > 0.0f ? s->power : 420.0f;
                /* v107: projétil sempre nasce (ciclo nao e
                 * consumido mudo fora de alcance); gate so no som.
                 * v110: gate pelo retangulo visivel. */
                if (visivel)
                    g->audio_events |= RB4_SFX_SHOT;
                spawn_projectile(g, cx + s->vx * 34.0f,
                                 cy + s->vy * 34.0f,
                                 s->vx * spd, s->vy * spd);
            }
            break;
        }
        case RB4_SENSOR_LASER: {
            float x1, y1, x2, y2, qx, qy, dx, dy;
            Rb4Segment seg;
            if (s->aux <= 0.5f && sensor_on(g, s)) {
                /* Varredura m3: direct = sentido inicial,
                 * speedRaw = rad/s; limites vx..vy em graus.
                 * direct 0 = feixe fixo no angulo rot. */
                if (s->direct == 0.0f) {
                    s->angle = s->rot;
                } else if (s->direct == 2.0f) {
                    /* v98: orbe giratorio continuo (38/40). */
                    float spd = fabsf(s->speed_raw) * 57.2958f;
                    if (spd < 1.0f) spd = 43.0f;
                    s->angle += spd * dt;
                    if (s->angle >= 360.0f) s->angle -= 360.0f;
                } else {
                    /* v144: medido no video original (31/32):
                     * speed=1 varre ~31,5 graus/s (nao 57,3) e
                     * pausa ~1 s no limite A (vx). Sem pausa
                     * confirmada no limite B; phase sem
                     * semantica confirmada, nao usado. */
                    float spd = fabsf(s->speed_raw) * 31.5f;
                    float lo = s->vx < s->vy ? s->vx : s->vy;
                    float hi = s->vx > s->vy ? s->vx : s->vy;
                    if (spd < 1.0f) spd = 23.6f;
                    if (s->pause_t > 0.0f) {
                        s->pause_t -= dt;
                        s->angle = s->vx;
                        if (s->pause_t <= 0.0f) {
                            s->pause_t = 0.0f;
                            s->angle_dir = s->vy > s->vx ? 1 : -1;
                        }
                    } else {
                        s->angle += spd * (float)s->angle_dir * dt;
                        if (s->angle >= hi) {
                            s->angle = hi; s->angle_dir = -1;
                        }
                        if (s->angle <= lo) {
                            s->angle = lo; s->angle_dir = 1;
                        }
                        if (s->vx != s->vy && s->angle == s->vx)
                            s->pause_t = 1.0f;
                    }
                }
            }
            /* v126: jogador longe do alcance possivel: sem
             * varrer segmentos; estado acompanha em silencio */
            {
                float reach = s->aux > 0.5f
                    ? sqrtf((s->x2 - s->x) * (s->x2 - s->x) +
                            (s->y2 - s->y) * (s->y2 - s->y))
                    : (s->power > 0.0f ? s->power : 510.0f);
                float ddx = g->px - s->x, ddy = g->py - s->y;
                float lim = reach + r + 40.0f;
                if (ddx * ddx + ddy * ddy > lim * lim) {
                    int on = sensor_on(g, s) ? 1 : 0;
                    /* v130: ligou longe = som pendente p/ quando
                     * aproximar; ja nasceu ligado nao toca. */
                    if (on && !s->state) s->laser_sounded = 0;
                    s->state = on;
                    /* v135: laser fixo visivel com jogador longe
                     * mantem o cache do render (antes invalidava
                     * todo passo e o render varria segmentos por
                     * frame: fases 51/52/54/56). Desligado ou
                     * angulo/emissor mudado invalida. */
                    if (!on) {
                        s->beam_valid = 1; s->beam_on = 0;
                        s->beam_angle = s->angle;
                        s->beam_sx = s->x; s->beam_sy = s->y;
                    } else if (s->beam_valid &&
                               (s->beam_angle != s->angle ||
                                s->beam_sx != s->x ||
                                s->beam_sy != s->y))
                        s->beam_valid = 0;
                    /* v136: plataforma movel cruzando o feixe
                     * (48/49) invalida o cache visual; dano ja
                     * recalculava ao aproximar. */
                    if (on && s->beam_valid && s->beam_on) {
                        int bi;
                        float bx0 = s->beam_x1 < s->beam_x2 ?
                                    s->beam_x1 : s->beam_x2;
                        float bx1 = s->beam_x1 > s->beam_x2 ?
                                    s->beam_x1 : s->beam_x2;
                        float by0 = s->beam_y1 < s->beam_y2 ?
                                    s->beam_y1 : s->beam_y2;
                        float by1 = s->beam_y1 > s->beam_y2 ?
                                    s->beam_y1 : s->beam_y2;
                        for (bi = 0; bi < lv->body_count; bi++) {
                            Rb4Body *bb = &lv->bodies[bi];
                            if (bb->sensor || bb->dynamic == 0)
                                continue;
                            if (bb->vx == 0.0f && bb->vy == 0.0f &&
                                bb->x == bb->prev_x &&
                                bb->y == bb->prev_y)
                                continue;
                            if (bb->x + bb->w * 0.5f >= bx0 &&
                                bb->x - bb->w * 0.5f <= bx1 &&
                                bb->y + bb->h * 0.5f >= by0 &&
                                bb->y - bb->h * 0.5f <= by1) {
                                s->beam_valid = 0;
                                break;
                            }
                        }
                    }
                    break;
                }
            }
            if (!laser_beam(g, s, &x1, &y1, &x2, &y2)) {
                s->beam_valid = 1; s->beam_on = 0; /* v134 */
                s->beam_angle = s->angle;
                s->beam_sx = s->x; s->beam_sy = s->y; /* v135 */
                /* v102: som liga/desliga so perto do jogador. */
                if (s->state && sfx_visivel(g, s->x, s->y))
                    g->audio_events |= RB4_SFX_LASER_OFF;
                s->state = 0;
                s->laser_sounded = 0;
                break;
            }
            if (!s->state || !s->laser_sounded) {
                /* v130: laser que ligou longe (early-out mudo)
                 * toca o liga quando o jogador aproxima. */
                s->state = 1;
                if (sfx_visivel(g, s->x, s->y)) {
                    g->audio_events |= RB4_SFX_LASER_ON;
                    s->laser_sounded = 1;
                }
            }
            /* v134: render reutiliza este feixe em vez de
             * varrer segmentos/corpos de novo no mesmo frame. */
            s->beam_x1 = x1; s->beam_y1 = y1;
            s->beam_x2 = x2; s->beam_y2 = y2;
            s->beam_valid = 1; s->beam_on = 1;
            s->beam_angle = s->angle;
            s->beam_sx = s->x; s->beam_sy = s->y; /* v135 */
            memset(&seg, 0, sizeof(seg));
            seg.x1 = x1; seg.y1 = y1; seg.x2 = x2; seg.y2 = y2;
            closest_on_segment(g->px, g->py, &seg, &qx, &qy);
            dx = g->px - qx; dy = g->py - qy;
            if (dx * dx + dy * dy < (r * 0.7f) * (r * 0.7f)) {
                if (g->invuln_t <= 0.0f)
                    g->audio_events |= RB4_SFX_LASER; /* v99 pl_laser */
                /* v165 (Lucas): laser mata imediatamente
                 * (antes era dano com knockback). Animacao
                 * propria aguardando imagens dele. */
                instant_death_kind(g, RB4_DEATH_LASER, qx, qy);
            }
            break;
        }
        case RB4_SENSOR_TRIANGLE: {
            /* v162: nao e placa de aviso, e o LaserTurner do
             * original: tocar desliga os lasers do grupo por
             * fullDelay segundos (period ja carrega o valor);
             * fullDelay=0 desliga de vez e o triangulo some
             * (taken). Tocar de novo renova o tempo. pause_t =
             * tempo restante (reset zera pause_t/state; taken
             * so limpa no restart completo). */
            int grp = triangle_turner_group(g, s);
            if (grp <= 0 || s->taken) break;
            if (s->state && s->period > 0.0f) {
                s->pause_t -= dt;
                if (s->pause_t <= 0.0f) {
                    s->pause_t = 0.0f;
                    s->state = 0;
                }
            }
            if (circle_rect_overlap(g->px, g->py, r * 0.85f,
                                    s->x, s->y, s->w, s->h)) {
                s->state = 1;
                if (s->period > 0.0f) s->pause_t = s->period;
                else s->taken = 1;
            }
            break;
        }
        default:
            break;
        }
        if (g->state != RB4_STATE_JOGANDO) return;
    }
    /* v162: body_90 da fase 69 e a faixa de espinhos da lateral
     * direita do cargo (Level_69 marca o corpo com a flag de
     * espinho do b2Body; contato chama Player::Prick). Corpo
     * sensor/noDraw unico da fase; sem desenho novo, mesmo dano
     * dos espinhos kind 0. */
    if (lv->id == 69 && g->state == RB4_STATE_JOGANDO) {
        int bi;
        for (bi = 0; bi < lv->body_count; bi++) {
            Rb4Body *b = &lv->bodies[bi];
            float o = r * 0.85f; /* contato, como espinho kind 0 */
            if (!b->sensor || !b->no_draw) continue;
            if (point_in_body_g(g, b, g->px, g->py) ||
                point_in_body_g(g, b, g->px + o, g->py) ||
                point_in_body_g(g, b, g->px - o, g->py) ||
                point_in_body_g(g, b, g->px, g->py + o) ||
                point_in_body_g(g, b, g->px, g->py - o)) {
                damage_player(g, g->px < b->x ? -1.0f : 1.0f);
                break;
            }
        }
    }
    for (i = 0; i < RB4_MAX_PROJECTILES; i++) {
        Rb4Projectile *p = &g->projectiles[i];
        float dx, dy, pr;
        int j;
        if (!p->alive) continue;
        p->t += dt;
        if (p->gravity != 0.0f) p->vy += p->gravity * dt;
        p->x += p->vx * dt; p->y += p->vy * dt;
        if (p->t > 4.5f || p->y > lv->height + 300.0f) {
            p->alive = 0; continue;
        }
        pr = p->radius > 0.0f ? p->radius : 10.0f;
        for (j = 0; j < lv->segment_count && p->alive &&
             p->t >= p->terrain_grace; j++) { /* v133 */
            const Rb4Segment *sg = &lv->segments[j];
            float qx, qy;
            if (p->x < sg->minx - pr || p->x > sg->maxx + pr ||
                p->y < sg->miny - pr || p->y > sg->maxy + pr) /* v131 bbox */
                continue;
            closest_on_segment(p->x, p->y, sg, &qx, &qy);
            dx = p->x - qx; dy = p->y - qy;
            if (dx * dx + dy * dy < pr * pr) p->alive = 0;
        }
        /* v104: tiro nao atravessa porta/cargo/roda. */
        for (j = 0; j < lv->body_count && p->alive; j++) {
            Rb4Body *b = &lv->bodies[j];
            float hw, hh;
            if (b->sensor || b->kind == RB4_BODY_BUTTON) continue;
            if (b->kind == RB4_BODY_DOOR && b->state) continue;
            body_half_g(g, b, &hw, &hh);
            if (fabsf(p->x - b->x) < hw + pr * 0.5f &&
                fabsf(p->y - b->y) < hh + pr * 0.5f)
                p->alive = 0;
        }
        if (!p->alive) continue;
        dx = g->px - p->x; dy = g->py - p->y;
        if (dx * dx + dy * dy <
            (r * 0.85f + pr * 0.5f) * (r * 0.85f + pr * 0.5f)) {
            p->alive = 0;
            damage_player(g, dx < 0.0f ? -1.0f : 1.0f);
        }
    }
}
