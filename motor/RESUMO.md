# RESUMO — rodada de recriação do motor (nativo, sem toolchain Xbox)

Data: 2026-12-17 (America/Manaus). Escopo cumprido: motor C99 portátil em
`motor/`, testes automatizados, frames de prova e benchmark nativos.
**Nenhuma toolchain foi baixada nesta rodada e nenhum `default.xex` novo
foi compilado**; zip original e `RedBall4-Xbox360-default.zip` intactos.

## Problemas relatados pelo Lucas e como foram tratados

1. **Menu diferente da imagem de referência** — o asset
   `rb4-menu-screen.argb` já era a imagem certa (1280×720); o defeito era
   de renderização no console (provável fallback procedural). O motor novo
   desenha esse asset em tela cheia a partir da memória, com anel de
   seleção sobre PERSONAGENS / INÍCIO / CONFIGURAÇÕES. Prova:
   `provas/01-menu-inicio.png` e `02-menu-personagens.png` (idênticas à
   referência, só com o anel por cima).
2. **Jogo travando** — assets carregados uma vez, zero alocação por
   quadro, timestep fixo 1/60 com acumulador e teto de 5 passos (quadro
   longo descarta o excesso em vez de acumular), clipping do que está
   fora da tela, caminho opaco rápido e blit sem divisão float por pixel
   (essa última otimização cortou o render de gameplay de 6,4 para
   ~2,5 ms/frame na VM). Fundo com parallax corrigido para acompanhar a
   câmera como no Unity (sem emenda de repetição).
3. **Colisão da última plataforma** — colisão círculo×segmento refeita do
   zero: ponto mais próximo do segmento independente da direção
   (`x1 > x2` inclusive), normal real (chão/parede/teto), projeção da
   velocidade e substeps de 1/240 s. Testes específicos cobrem o topo da
   plataforma (3203,322→3408,320), a rampa lateral (3376,404→3328,339),
   o chão final (3407,316→3627,318), rolamento sobre o topo até a
   bandeira e queda rápida (vy=3000) sem tunelamento.

## Resultados

- **Testes: 33 verificações, 0 falhas** (`make test`). Incluem menu e
  placeholders, spawn, altura do pulo 111,7 px, última plataforma
  (pousa com base em 321,4 e fica apoiada), escada (base 370,3), ponte
  (base 452,5), andar pelo terreno inicial, caixa (apoiada em 492,6,
  empurrável 3199→3247, bola fica em cima), estrela, queda/reset,
  pausa, clamp de câmera (2340) e teto de passos do acumulador.
- **Benchmark nativo (VM x86_64, só referência — não é o hardware):**
  menu ≈ 0,2–0,5 ms/frame; gameplay ≈ 2,3–2,6 ms/frame (câmera varrendo a
  fase inteira, 600 frames); física ≈ 0,0045 ms/passo. No Xbox, a camada
  de plataforma deve preferir quads texturizados na GPU; o render em
  software fica como fallback.
- **Provas renderizadas com os assets reais** em `provas/`:
  `01-menu-inicio`, `02-menu-personagens`,
  `03-personagens-placeholder`, `04-gameplay-inicio`,
  `05-gameplay-escada`, `06-gameplay-ultima-plataforma` (bola apoiada na
  tábua, caixa e estrela embaixo, bandeira à direita) e `07-fim-de-fase`.

## Arquivos

- `src/rb4.h`, `src/rb4.c` — núcleo (loader, física, colisão, render).
- `src/main_native.c` — harness de provas/benchmark (PNG via zlib).
- `tests/test_motor.c` — testes automatizados.
- `Makefile`, `README.md` (com crédito a Nguyen Khan/WHKnightZ),
  `provas/*.png`, binários nativos `rb4_native` e `test_motor`.

## Próximos passos (camada Xbox)

1. Montar a toolchain aberta autorizada e compilar exemplo mínimo até
   `default.xex` (conferir magic `XEX2`, tamanho, sha256).
2. Camada de plataforma: vídeo 1280×720 (GPU de preferência), controle
   (A/B/Start/RB/analógico), arquivos em `game:\redball4\...` e
   `game:\levels\...`, log para depuração no console.
3. Pacote Aurora novo para o Lucas testar menu/travamento/última
   plataforma no hardware; calibrar damping e caixa com o retorno dele.
4. Depois: áudio `.ogg` do repositório Unity, telas reais de
   Personagens/Configurações e próximas fases.

## Atualização — camada Xbox e build nova compilada

A camada de plataforma Xbox foi criada em `../xbox/` (xexkit, sem
XDK): vídeo tiled com escala/letterbox a partir do framebuffer
1280×720, controle mapeado, arquivos via `game:/`, log em
`game:/redball4.log` e tela de erro para asset ausente. Detalhes e
comando único de build em `../xbox/BUILD-XBOX.md`
(`../xbox/build.sh`).

- `build/redball4/default.xex` gerado: 303.104 bytes, magic `XEX2`,
  Title ID `0x52423431` (mesmo da build anterior).
- Testes nativos refeitos após a integração: **33 verificações,
  0 falhas** (motor não foi alterado).
- Pacote pronto para o Lucas testar na Aurora:
  `~/workspace/your_files/RedBall4-Xbox360-build-nova.zip`
  (jogo + assets + LEIA-ME + `TesteToolchain/default.xex` mínimo).
- Limitações: sem áudio, Personagens/Configurações placeholder,
  só Level 1. Menu/travamento/última plataforma no hardware só o
  teste no console confirma.

## Atualizacao — build v3

Retorno da v2 no hardware: fluido, mas menu menor/personagens
cortados, anel fora do centro, resolucao baixa, Guide com fundo
branco; pedidos de ponte balancando e caixa mais devagar. A v3
recompoe o menu da referencia (tools/gerar_menu.py, assets em
../assets-v3), sobe o framebuffer para 960x540 com apresentacao
nativa 2x em 1080p, volta a superficie nativa (fundo do Guide),
adiciona mola de deflexao na ponte (visual + colisao) e limita o
empurrao da caixa a 150 px/s. 49 verificacoes nativas, 0 falhas;
provas novas 00/02b/05b. Detalhes em ../xbox/BUILD-XBOX.md.
Pacote: ~/workspace/your_files/RedBall4-Xbox360-build-nova-v3.zip.

## Atualizacao — build v4

Abas Personagens/Configuracoes reais (assets-v4, tools/gerar_abas.py),
8 bolas extraidas da referencia e usadas no gameplay, audio PCM +
mixer (AUDIO.md), save em redball4-save.txt. Correcoes da v3:
full-bleed nitido sem faixa desfocada a 96%, framebuffer 1280x720
com apresentacao nativa 1,5x (2->3 px) em 1080p / 1:1 em 720p, e
ponte com deformacao continua por coluna (sem frestas/riscos
brancos; teste de varredura + prova 05c). 69 verificacoes do motor
+ teste de audio, 0 falhas. Pacote:
~/workspace/your_files/RedBall4-Xbox360-build-nova-v4.zip
(11.863.070 bytes, 75 arquivos). Detalhes em ../xbox/BUILD-XBOX.md.

## Atualizacao — build v5

Idiomas PT/ES/EN na linha Idioma das Configuracoes (esquerda/
direita/A cicla, aplica na hora, persiste no save; save antigo sem
o campo = Portugues). Assets em ../assets-v5 gerados por
tools/gerar_idiomas.py: menu/personagens/config por idioma
(texto gravado apagado por inpaint e redesenhado com a fonte do
jogo nos mesmos centros), valores ES/EN como sprites (til de
ESPANOL desenhado; fonte nao tem N-til), bandeiras Brasil/Espanha/
EUA como sprites, pausa/fim traduzidos. 84 verificacoes do motor
+ teste de audio, 0 falhas; provas 11-15 por idioma. Pacote:
~/workspace/your_files/RedBall4-Xbox360-build-nova-v5.zip
(15.254.509 bytes, 93 arquivos). Detalhes em ../xbox/BUILD-XBOX.md.

## Atualizacao — build v6 (robustez de abertura)

A v4 travava no console em tela preta (log so com o cabecalho):
a carga inteira acontecia antes do primeiro present/log. V6: log
por etapa com flush, tela de carregamento apresentada durante a
carga, menu antes do audio, so telas do idioma atual residentes
(recarga sob demanda), musica em streaming (512 KB), sprite lido
direto no buffer final e caches de placement adiados um por
quadro. Memoria viva ~61 MB -> ~39 MB. 84 verificacoes + audio,
0 falhas. Pacote v6 em ~/workspace/your_files/. Detalhes em
../xbox/BUILD-XBOX.md.

## Atualizacao — build v7 (seletor, vidas, medalhas)

Lucas aprovou a v6 no console ("simplesmente fantastico") e pediu:
sem timer/contador numerico; coracoes de vidas; medidor de estrelas
com medalhas bronze 30% / prata 70% / ouro 100% a direita; seletor
de fases com 3 mundos (Colinas Verdes 1-15, Floresta Profunda
16-30, Fabrica Escura 31-45) e botoes bloqueados com cadeado;
corrigir grama dentro da 1a construcao de madeira.

Implementado: HUD coracoes sup. esquerdo + medidor sup. direito
(marcas 30/70, medalhas conquistadas a direita); 3 vidas, cair
perde 1 e renasce no inicio mantendo estrelas, zerar = game over
-> seletor, entrar na fase restaura; medalha/desbloqueio
persistentes no save (desbloqueadas=, medalhas= lista de 45;
save antigo compativel); concluir a fase 1 desbloqueia a 2
(vermelha, mas selecionar mostra "EM BREVE!" nos 3 idiomas ate a
fase existir), medalha ao lado do botao no seletor; seletor com
grade 5x3, LB/RB e bordas trocam de mundo, titulos traduzidos
(Bosque Profundo/Fabrica Oscura, Green Hills/Deep Forest/Dark
Factory), telas do seletor carregadas sob demanda (1 residente,
abertura da v6 intacta); fim de fase sem tempo, com estrelas e
medalha, volta ao seletor. Bug da grama: faixa verde gravada na
borda esquerda de rb4-stair-ramp virava retangulo sob a construcao
ao rotacionar -90 graus; 16.075 px verdes removidos do sprite
(assets-v7, tools/gerar_v7.py). 107 verificacoes + audio, 0
falhas; provas 17/18/19. Pacote:
~/workspace/your_files/RedBall4-Xbox360-build-nova-v7.zip
(26.101.653 bytes, 108 arquivos). Detalhes em ../xbox/BUILD-XBOX.md.

## Atualizacao — build v8 (feedback da v7 + bandeira + credito)

Lucas testou a v7: jogador rapido demais (parecia 2x), medidor de
estrelas grande com separacoes mostrando as 3 medalhas, titulo do
Mundo 2 centralizado (quer no canto direito como M1/M3), bandeira
da Espanha pixelada/amarronzada; depois pediu credito "LUSKINGBR"
no canto superior direito do menu inicial apenas.

Velocidade: nenhuma regressao achada — constantes do level01.json
e timestep identicos desde a v6 (max/aceleracoes 553,846 px/s,
passo fixo 1/60). Aplicado na carga da fase: velocidade maxima
-30% (553,8 -> 387,7 px/s, medido correndo 387,5) e aceleracoes
-10% (498,5), porque -30% na aceleracao trava a subida da primeira
colina (gravidade na rampa vence; teste de travessia falhava em
px~640; com -10% passa). Pulo/gravidade intactos; salto em corrida
no plano ~369 px; ponte/caixa (teto 150)/ultima plataforma/bandeira
continuam nos testes. HUD: medidor 286x36 -> 200x28, mais a direita
(bx 742 -> 975), sem marcas 30/70, e so a maior medalha atual a
direita dele (provas 17/17b/17c). Assets em ../assets-v8
(tools/gerar_v8.py): titulo do Mundo 2 redesenhado a direita
(borda x=1245) nos 3 idiomas apagando o retangulo inteiro do titulo
antigo com feather (sem fantasma no ceu; provas 20-*); bandeiras
ES/EN redesenhadas e onduladas em 8x com remapeamento subpixel
(a ondulacao antiga deslocava colunas inteiras apos reduzir,
gerando os degraus), Espanha vermelho-vivo/amarelo 1:2:1 com
brasao simplificado legivel, PT realcada (prova
21-bandeiras-ampliadas, 13-config-es); sprite rb4-credito-luskingbr
(158x38, fonte do jogo) desenhado so no menu, canto superior
direito dentro da area segura. 111 verificacoes + audio, 0 falhas.
Pacote: ~/workspace/your_files/RedBall4-Xbox360-build-nova-v8.zip
(25.976.329 bytes, 109 arquivos, testzip OK; default.xex 389.120
bytes, XEX2, sha256 4e61f10d...55db). Detalhes em
../xbox/BUILD-XBOX.md.

## Atualizacao — build v9 (velocidade maxima +20% sobre a v8)

Lucas testou a v8 e achou a bola muito lenta; pediu +20% na
velocidade maxima. RB4_RUN_SPEED_FACTOR 0,70 -> 0,84
(0,70 x 1,20) sobre a constante do level01.json (553,846 px/s):
387,7 -> 465,2 px/s (medido correndo no plano 465,0). Aceleracao
(-10% = 498,5), pulo (553,8) e gravidade inalterados. Travessias
criticas seguem nos testes: colina inicial, ponte balancando,
caixa (teto 150, chega a rampa 3199->3247), ultima plataforma e
bandeira; salto em corrida no plano ~465 px. Assets iguais aos da
v8 (assets-v8). 111 verificacoes + audio, 0 falhas. Pacote:
~/workspace/your_files/RedBall4-Xbox360-build-nova-v9.zip
(25.976.375 bytes, 109 arquivos, testzip OK; default.xex 389.120
bytes, XEX2, sha256 47f6577a...73fd). Detalhes em
../xbox/BUILD-XBOX.md.

## v10 (2026-12-18) — 45 fases
Motor orientado a dados (JSON por fase, so a fase atual residente),
inimigos/mecanicas/chefes dos 3 videos do Lucas, medalha a esquerda
do medidor, musicas por mundo extraidas dos videos. 165 verificacoes
(incl. travessia simulada das 45 fases) + audio, 0 falhas. Provas
inicio/meio/fim das 45 em provas-v10/ com comparacao aos quadros dos
videos. Pacote ~/workspace/your_files/RedBall4-Xbox360-build-nova-v10.zip
(37.994.213 bytes, 192 arquivos; default.xex 446.464 bytes, XEX2,
sha256 26f42c53...cd3). Detalhes em ../assets-v10/V10.md.

## v11 (2026-12-18)
Fases 2–45 refeitas por traçado de panoramas costurados dos vídeos
(analise-videos/panoramas/, escala 1,15), fase 1 intacta. Mecânicas
especiais reais no motor: pedra, carrinho, gangorra, catapulta,
tirolesa, balanço, moinho, martelo, alavanca/ponte levadiça, loop;
câmera vertical. Inimigos com sprites das imagens do Lucas: preto
1 pisada, chifres/capacete 2, ninja faixa vermelha salta, robô olho
vermelho. Testes: 174 verificações + áudio; travessia geométrica
44/44 (tools/verificar_travessia.py); bot simples conclui 25/45
(não usa todas as mecânicas). Pacote v11: 38.103.330 bytes,
default.xex 466.944 bytes XEX2 sha256 24aa7bb4…c7862.
