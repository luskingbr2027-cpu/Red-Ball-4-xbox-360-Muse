# Áudio — conversão e mixer (build v4)

Sons do repositório autorizado `Unity_Red_Ball/Assets/Audios/`
(Nguyen Khan / WHKnightZ) convertidos para PCM cru + mixer portátil
`motor/src/rb4_audio.h/.c`. Nada aqui altera `rb4.*`, a plataforma
Xbox ou os Makefiles: a integração é ligar o mixer no loop da
plataforma (trecho abaixo).

## Formato escolhido

PCM cru **int16 big-endian (`s16be`)**, sem cabeçalho, canais
intercalados. O PPC do Xbox 360 é big-endian, então o mixer lê as
amostras direto da memória, sem conversão por amostra (no PC x86 o
byteswap é feito uma única vez na carga).

| arquivo | fonte | taxa | canais | duração | bytes | loop |
|---|---|---|---|---|---|---|
| `musica.pcm` | Background.ogg (181,7 s) | 24000 Hz | mono | 180,37 s | 8.657.580 | sim |
| `pulo.pcm` | Jump.ogg | 48000 Hz | estéreo | 0,32 s | 60.724 | não |
| `estrela.pcm` | Star.ogg | 48000 Hz | estéreo | 1,19 s | 228.464 | não |
| `queda.pcm` | Fall.ogg | 48000 Hz | estéreo | 1,28 s | 245.248 | não |
| `vitoria.pcm` | Win.ogg | 48000 Hz | estéreo | 2,16 s | 414.148 | não |
| `dano.pcm` | Damage.ogg | 48000 Hz | estéreo | 0,40 s | 76.148 | não |

Total: **9.682.312 bytes (9,23 MiB)** em
`assets-v4-audio/redball4/audio/` (+ `audio.json`, o manifest com
taxa/canais/amostras/loop de cada um). No zip o PCM quase não
comprime (~8,95 MB); em RAM são os mesmos ~9,7 MB, carregados 1x.

Por que a música é 24 kHz mono: em 48 kHz estéreo ela daria ~34,9 MB
de PCM. Em 24 kHz mono são 8,66 MB e o mixer faz upsample ×2 com
interpolação linear (custo ~zero). Compromisso: banda limitada a
~12 kHz e sem largura estéreo — o original é quase mono
(lado/meio RMS = 0,21), então a perda é pequena. Efeitos ficam em
48 kHz estéreo, a taxa nativa do `xex_audio`, sem resampling na
mixagem.

Tratamentos na conversão (todos no script, reproduzíveis):

- Resampling/downmix com ffmpeg (soxr, precisão 28).
- **Corte do silêncio final** (última amostra acima de −60 dBFS +
  margem de 30–100 ms): a música tinha ~1,45 s de silêncio depois do
  fade-out e os efeitos, caudas de silêncio; sem o corte o loop
  teria um buraco. O fade-out da música é mantido — a faixa não tem
  loop musical seamless, então o loop é "fade-out + reinício", como
  no clone Unity.
- **Ganho 0,8 nos efeitos**: os .ogg têm overshoot de decodificação
  (picos float de 1,03 a 1,18) e clipariam ao quantizar. Ganho
  uniforme para preservar o balanço relativo.
- **Ganho 0,72 na música**: o downmix do ffmpeg soma L+R com
  coeficiente ~0,707 (pico 0,998, +2,8 dB vs. original); 0,72
  restaura o nível original e dá headroom.
- Dither TPDF com semente fixa antes de quantizar para int16.

## Como regenerar

```sh
python3 motor/tools/converter_audio.py
# opcional: --origem DIR (padrão Unity_Red_Ball/Assets/Audios)
#           --saida DIR  (padrão assets-v4-audio/redball4/audio)
```

Requer `ffmpeg`/`ffprobe` no PATH; só biblioteca padrão do Python.
O script confere `bytes = amostras × canais × 2` de cada arquivo e
regenera o `audio.json`. Se mudar taxa/canais de algum som, ajuste
as constantes correspondentes em `rb4_audio.h` (o mixer não lê o
manifest; ele assume música 24 kHz mono e efeitos 48 kHz estéreo).

## Mixer (`rb4_audio.h/.c`, C99, sem alocação por quadro)

- `rb4_audio_init(&audio, base_dir)` carrega
  `<base_dir>/redball4/audio/*.pcm` (mesmo padrão do `rb4_init`;
  no Xbox, `base_dir = "game:"`). Retorna quantos sons carregaram
  (0–6); arquivo ausente não é fatal, só fica em silêncio.
  `rb4_audio_init_dir` recebe a pasta dos .pcm diretamente.
- `rb4_audio_set_musica(&audio, ligada)` — fade de ~15 ms;
  desligar **pausa a posição** (religar retoma de onde parou).
- `rb4_audio_set_som(&audio, ligado)` — fade de ~5 ms, mata as
  vozes; disparos com som desligado são ignorados.
- `rb4_audio_play(&audio, RB4_AUDIO_PULO|ESTRELA|QUEDA|VITORIA|DANO)`
  e `rb4_audio_play_events(&audio, mascara)` — os bits da máscara
  têm os mesmos valores de `RB4_SFX_*` em `rb4.h`, então
  `rb4_take_audio_events(&g)` pode ser passado direto (o bit 4,
  dano, fica reservado: o motor ainda não emite esse evento).
  Até **8 vozes** simultâneas; o mesmo efeito pode sobrepor a si
  mesmo; com as 8 ocupadas, a voz mais antiga é roubada.
- `rb4_audio_set_volumes(&audio, musica, som)` — 0..1;
  padrões música 0,70 / som 0,95.
- `rb4_audio_render(&audio, left, right)` — 256 floats por canal;
  `rb4_audio_render_frame(&audio, frame)` escreve direto num quadro
  do `xex_audio_next()` (L em `frame[0..255]`, R em
  `frame[256..511]`, demais canais intocados). Saída com soft clip
  acima de 0,8 (assíntota em 1,0): picos somados comprimem suave
  em vez de clipar.

## Integração no loop Xbox

Segundo `toolchain/xexkit/docs/wiki/Audio.md`: callback a cada
5,33 ms (256 amostras a 48 kHz), fila curta estala, ~5 quadros de
fila é um bom alvo preenchendo **várias vezes por quadro de vídeo**
(não só uma vez por vblank). Esboço para a plataforma:

```c
static Rb4Audio audio;
xex_audio_open();
rb4_audio_init(&audio, "game:");
rb4_audio_set_musica(&audio, g.music_on);   // toggles do save
rb4_audio_set_som(&audio, g.sound_on);

/* chamar em vários pontos do quadro (antes/depois do flip,
 * nas esperas), não só 1x por frame: */
static void preencher_audio(void) {
    rb4_audio_set_musica(&audio, g.music_on);  // barato, idempotente
    rb4_audio_set_som(&audio, g.sound_on);
    rb4_audio_play_events(&audio, rb4_take_audio_events(&g));
    while (xex_audio_queued() < 5) {
        float *f = xex_audio_next();
        if (!f) break;
        rb4_audio_render_frame(&audio, f);
        xex_audio_queue();
    }
}
```

Latência resultante: ~5 × 5,33 ms de fila + ~21 ms do sistema.
Monitorar `xex_audio_underruns()` no log: se subir, preencher com
mais frequência ou aumentar a fila. Os assets precisam ir no pacote
como `redball4/audio/*.pcm` (copiar de `assets-v4-audio/redball4/`).

## Teste nativo

```sh
gcc -std=c99 -O2 -Wall -Wextra -Imotor/src \
    motor/tests/test_audio.c motor/src/rb4_audio.c -o /tmp/test_audio -lm
/tmp/test_audio            # base padrão: assets-v4-audio
```

Resultado nesta VM (gcc 13.3, `-pedantic` limpo): **tudo passou**.
Números: música RMS 0,100 / pico 0,48 em 5 s; loop inteiro de
180,4 s renderizado com exatamente 1 volta de posição, RMS 0,102,
pico 0,50, sem buraco; música desligada = silêncio exato e posição
congelada; pulo RMS 0,117 / pico 0,78; som desligado silencia
disparo e efeito em curso; 20 disparos simultâneos limitados a
8 vozes; estresse com música + 5 efeitos a cada 100 ms por 3 s:
pico 0,98, **0 amostras clipadas** (soft clip); cenário realista
(música + pulo + estrela): pico 0,88. Custo no PC: ~5,8 µs por
quadro de 256 amostras (no PPC será mais, mas continua folgado
perto dos 5,33 ms do quadro).

## Limitações

- Música mono e limitada a ~12 kHz (ver compromisso acima). Se o
  tamanho do pacote virar problema, o próximo passo seria IMA-ADPCM
  (¼ do tamanho, decodificador inteiro simples), ao custo de mais
  código e ruído de quantização; não foi feito agora.
- Loop da música não é seamless musical: é o fade-out original +
  reinício (a faixa-fonte é assim). Se o Lucas quiser loop contínuo,
  precisa achar um ponto de loop musical na faixa.
- Volumes padrão (0,70/0,95) são um ponto de partida; ajustar de
  ouvido no hardware com `rb4_audio_set_volumes`.
- `dano.pcm` está convertido e o mixer aceita o disparo, mas o
  motor ainda não emite evento de dano.
- Sem streaming: tudo fica em RAM (~9,7 MB). Carregar os 8,7 MB da
  música do `game:/` pode levar um instante na abertura; se isso
  atrasar o boot, carregar depois do primeiro quadro do menu.

## v10
- Musica por mundo: musica-mundo{1,2,3}.pcm extraidas dos videos do
  Lucas (trecho de gameplay normalizado, loop c/ crossfade, streaming
  24 kHz mono; efeitos de gameplay podem soar ao fundo). Troca via
  rb4_audio_set_musica_mundo conforme menu/seletor/fase.
- Novos efeitos sintetizados 48 kHz estereo: pisada, mola,
  checkpoint, coracao, botao, chefe. dano.pcm agora dispara no motor.
