# Red Ball 4 — motor do port para Xbox 360 (núcleo portátil)

Recriação do motor do jogo em **C99 independente de plataforma**, feita
porque o código-fonte do port anterior (build de teste 0.1.3.0) não estava
disponível. O núcleo reaproveita integralmente os arquivos que o Lucas já
tinha: `level01.json` (geometria, física e arte posicionada) e os 47
sprites `.argb` crus + `manifest.json`.

**Créditos:** baseado no repositório
[Unity_Red_Ball](https://github.com/WHKnightZ/Unity_Red_Ball), de
**Nguyen Khan (WHKnightZ)**, que autorizou expressamente o Lucas a usá-lo
para criar a versão de Xbox 360 e pediu para ver o resultado depois.
Red Ball 4 é um jogo da FDG Entertainment; este é um port privado, sem
distribuição pública.

## O que o motor faz

- Estados: **MENU / PERSONAGENS / CONFIGURAÇÕES / JOGANDO / PAUSA / FIM**.
- Menu desenhando `rb4-menu-screen` em **tela cheia 1280×720** (a imagem de
  referência com PERSONAGENS / INÍCIO / CONFIGURAÇÕES), com anel de seleção
  sobre os botões da própria imagem. Personagens e Configurações abrem
  telas placeholder ("EM BREVE") e voltam com A/B sem quebrar o menu.
- Física do `physics` do JSON: raio 22,15, gravidade 1358, pulo 554
  (~112 px), coyote 0,12 s, jump buffer 0,14 s, velocidade máxima 554.
- Colisão círculo × 52 segmentos de terreno **em qualquer direção**
  (muitos têm `x1 > x2`), com normal real distinguindo chão/parede/teto e
  substeps de 1/240 s — inclui a última plataforma (topo y≈321, rampa
  lateral e chão final perto da bandeira), escadas, ponte e caixa.
- Caixa empurrável (com velocidade mínima de empurrão), 4 estrelas,
  bandeira com animação de subida (33 quadros em 0,55 s), reinício ao
  cair, câmera com clamp, HUD de estrelas/tempo, pausa e reinício.
- Performance: assets carregados **uma única vez**, zero alocação por
  quadro, timestep fixo com acumulador e teto de 5 passos/quadro (sem
  espiral da morte), desenho só do visível com clipping, caminho rápido
  para pixels opacos (menu é cópia por linha) e mapa de colunas
  pré-calculado no blit com escala (sem divisão float por pixel).

## Estrutura

```
src/rb4.h          API do núcleo (entrada, estados, framebuffer)
src/rb4.c          motor: loader JSON/.argb, física, colisão, render
src/main_native.c  harness nativo: frames de prova (PNG) + benchmark
tests/test_motor.c testes automatizados de física/estados (33 verificações)
provas/            frames renderizados com os assets reais
Makefile           make test | make provas | make bench
```

## Como rodar (nativo)

```sh
make test    # compila e roda os testes
make provas  # gera provas/*.png
make bench   # ms/frame de menu/gameplay/física nesta máquina
```

Por padrão o `Makefile` lê os assets de
`../../redball4/RedBall4-Port-teste-0.1.3.0` (pasta com `redball4/` e
`levels/`); troque com `make BASE=/caminho/da/pasta test`.

## Controles (mapeamento esperado da camada Xbox)

| Entrada do núcleo | Controle Xbox 360 |
|---|---|
| `axis` | analógico esquerdo / D-pad ←→ |
| `jump_pressed/held`, `confirm_pressed` | A |
| `back_pressed` | B |
| `pause_pressed`, `confirm_pressed` (menu) | Start |
| `restart_pressed` | RB |
| `left_pressed/right_pressed` | D-pad / analógico (menu) |

## O que falta para o Xbox (próxima etapa)

1. **Toolchain aberta** montada e compilando um exemplo mínimo até
   `default.xex` (magic `XEX2` conferido) — fora do escopo desta rodada.
2. **Camada de plataforma Xbox**: apresentar o framebuffer 1280×720
   (idealmente quads texturizados na GPU usando os mesmos sprites; o
   render em software deste núcleo serve de fallback e de referência),
   ler o controle, e ler os arquivos nos caminhos `game:\redball4\...`
   e `game:\levels\...` (mesma estrutura do pacote atual da Aurora).
3. Teste no console do Lucas (menu, travamento, última plataforma) e
   calibragem: desaceleração ao soltar o controle (o JSON tem fricção 0;
   o motor usa damping próprio), massa/atrito da caixa.
4. Depois da Level 1 validada: áudio (`.ogg` do repositório Unity),
   telas reais de Personagens/Configurações e próximas fases (exige
   material de origem além da Level 1).

Nada aqui garante funcionamento no hardware — só o teste no console
confirma. Os números de benchmark são da VM nativa x86_64, não do
Xbox 360.
