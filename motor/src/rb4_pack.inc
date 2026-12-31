/* v247 (Lucas: 1121 arquivos demoram para passar ao
 * pendrive): os dados do jogo vao em 4 pacotes na raiz da
 * pasta do jogo -- dados-sprites.pak, dados-fases.pak,
 * dados-audio.pak, dados-cenas.pak -- e o motor le cada
 * arquivo de dentro do pacote, byte a byte igual ao
 * arquivo solto. Formato RB4P: cabecalho de 16 bytes
 * ("RB4P", versao u32 BE, nº de entradas u32 BE, bytes do
 * indice u32 BE), indice (por entrada: u16 BE tamanho do
 * nome, nome relativo a raiz, u32 BE offset, u32 BE
 * tamanho) e os dados crus concatenados. Sem compressao
 * nova: sprite da leve continua RB4Z dentro do pacote,
 * audio/cena continuam streaming por fatia (seek+read na
 * posicao da entrada), nada muda de visual/mecanica.
 *
 * rb4_fopen tenta primeiro o pacote da categoria do
 * caminho (.../redball4/assets/, .../redball4/audio/,
 * .../redball4/cenas/, .../levels/redball4/) e cai para o
 * arquivo solto se nao houver pacote/entrada -- as bases
 * de teste nativo (assets-v181[-leve]) seguem soltas e as
 * regressoes nao mudam. Pacote presente vence arquivo
 * solto velho esquecido na pasta. Indice de cada pacote e
 * lido uma vez e fica em RAM (~45 KB o de sprites); o
 * FILE* do pacote fica aberto com buffer de 128 KB e so
 * faz fseek quando a posicao pedida nao e a sequencial. */

typedef struct {
    char *name;       /* caminho relativo a raiz do jogo */
    uint32_t off;     /* offset dos dados no .pak */
    uint32_t size;    /* tamanho em bytes */
} Rb4PackEntry;

typedef struct {
    char path[512];
    FILE *f;
    long file_pos;    /* posicao atual do FILE* (-1 = ? ) */
    char *iobuf;
    Rb4PackEntry *entries;
    int count;
    int ok;
} Rb4Pack;

#define RB4_MAX_PACKS 8
static Rb4Pack rb4_packs[RB4_MAX_PACKS];
static int rb4_pack_count;

struct Rb4File {
    FILE *loose;      /* arquivo solto (fallback) */
    Rb4Pack *pack;    /* ou fatia de pacote */
    uint32_t off;
    uint32_t size;
    long pos;
};

static uint32_t rb4_pack_be32(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void rb4_pack_load(Rb4Pack *pk)
{
    unsigned char hdr[16];
    unsigned char *idx = NULL;
    uint32_t count = 0, idx_bytes, i;
    size_t at = 0;

    pk->ok = 0;
    pk->f = fopen(pk->path, "rb");
    if (!pk->f) return;
    /* Audio: buffer de 32 KB p/ o refill da musica fatiar
     * a leitura do pendrive (v247); demais pacotes 128 KB. */
    {
        size_t iobuf_n = strstr(pk->path, "dados-audio.pak")
                             ? 32768u : 131072u;
        pk->iobuf = (char *)malloc(iobuf_n);
        if (pk->iobuf)
            setvbuf(pk->f, pk->iobuf, _IOFBF, iobuf_n);
    }
    if (fread(hdr, 1, 16, pk->f) != 16 ||
        memcmp(hdr, "RB4P", 4) != 0 ||
        rb4_pack_be32(hdr + 4) != 1)
        goto fail;
    count = rb4_pack_be32(hdr + 8);
    idx_bytes = rb4_pack_be32(hdr + 12);
    if (count == 0 || count > 4096 || idx_bytes == 0 ||
        idx_bytes > 1048576u)
        goto fail;
    idx = (unsigned char *)malloc(idx_bytes);
    pk->entries = (Rb4PackEntry *)calloc(count,
                                         sizeof(Rb4PackEntry));
    if (!idx || !pk->entries) goto fail;
    if (fread(idx, 1, idx_bytes, pk->f) != idx_bytes)
        goto fail;
    for (i = 0; i < count; i++) {
        unsigned int nlen;
        char *name;
        if (at + 2 > idx_bytes) goto fail;
        nlen = ((unsigned int)idx[at] << 8) | idx[at + 1];
        at += 2;
        if (nlen == 0 || nlen > 255 || at + nlen + 8 > idx_bytes)
            goto fail;
        name = (char *)malloc(nlen + 1);
        if (!name) goto fail;
        memcpy(name, idx + at, nlen);
        name[nlen] = '\0';
        at += nlen;
        pk->entries[i].name = name;
        pk->entries[i].off = rb4_pack_be32(idx + at);
        pk->entries[i].size = rb4_pack_be32(idx + at + 4);
        at += 8;
        if (pk->entries[i].off < 16u + idx_bytes)
            goto fail;
    }
    if (at != idx_bytes) goto fail;
    free(idx);
    pk->count = (int)count;
    pk->file_pos = 16L + (long)idx_bytes;
    pk->ok = 1;
    return;
fail:
    free(idx);
    if (pk->entries) {
        uint32_t j;
        for (j = 0; j < count && j < 4096u; j++)
            free(pk->entries[j].name);
        free(pk->entries);
        pk->entries = NULL;
    }
    fclose(pk->f);
    pk->f = NULL;
    free(pk->iobuf);
    pk->iobuf = NULL;
}

/* Acha (ou abre) o pacote de um caminho; devolve o pacote e
 * o nome relativo, ou NULL se o caminho nao e de dados. */
static Rb4Pack *rb4_pack_for_path(const char *path,
                                  char *rel, size_t rel_cap)
{
    static const struct { const char *marker; const char *pak; }
    cats[4] = {
        { "redball4/assets/", "dados-sprites.pak" },
        { "redball4/audio/",  "dados-audio.pak" },
        { "redball4/cenas/",  "dados-cenas.pak" },
        { "levels/redball4/", "dados-fases.pak" }
    };
    int c;
    for (c = 0; c < 4; c++) {
        const char *m = strstr(path, cats[c].marker);
        char pak_path[512];
        size_t root_len;
        int i;
        if (!m) continue;
        /* O marcador tem que ser componente de caminho:
         * inicio ou logo depois de '/'. */
        if (m != path && m[-1] != '/') continue;
        root_len = (size_t)(m - path);
        if (root_len > 0 && path[root_len - 1] == '/')
            root_len--;
        if (strlen(m) + 1 > rel_cap) return NULL;
        strcpy(rel, m);
        if (root_len == 0)
            snprintf(pak_path, sizeof(pak_path), "%s",
                     cats[c].pak);
        else {
            if (root_len + 1 + strlen(cats[c].pak) + 1 >
                sizeof(pak_path))
                return NULL;
            memcpy(pak_path, path, root_len);
            pak_path[root_len] = '/';
            strcpy(pak_path + root_len + 1, cats[c].pak);
        }
        for (i = 0; i < rb4_pack_count; i++)
            if (strcmp(rb4_packs[i].path, pak_path) == 0)
                return rb4_packs[i].ok ? &rb4_packs[i] : NULL;
        if (rb4_pack_count >= RB4_MAX_PACKS) return NULL;
        {
            Rb4Pack *pk = &rb4_packs[rb4_pack_count++];
            memset(pk, 0, sizeof(*pk));
            strcpy(pk->path, pak_path);
            pk->file_pos = -1;
            rb4_pack_load(pk);
            return pk->ok ? pk : NULL;
        }
    }
    return NULL;
}

Rb4File *rb4_fopen(const char *path)
{
    char rel[512];
    Rb4Pack *pk;
    Rb4File *rf;
    if (!path) return NULL;
    pk = rb4_pack_for_path(path, rel, sizeof(rel));
    if (pk) {
        int i;
        for (i = 0; i < pk->count; i++) {
            if (strcmp(pk->entries[i].name, rel) == 0) {
                rf = (Rb4File *)calloc(1, sizeof(Rb4File));
                if (!rf) return NULL;
                rf->pack = pk;
                rf->off = pk->entries[i].off;
                rf->size = pk->entries[i].size;
                rf->pos = 0;
                return rf;
            }
        }
    }
    rf = (Rb4File *)calloc(1, sizeof(Rb4File));
    if (!rf) return NULL;
    rf->loose = fopen(path, "rb");
    if (!rf->loose) {
        free(rf);
        return NULL;
    }
    return rf;
}

long rb4_fsize(Rb4File *rf)
{
    long cur, end;
    if (!rf) return -1;
    if (rf->pack) return (long)rf->size;
    cur = ftell(rf->loose);
    if (cur < 0 || fseek(rf->loose, 0, SEEK_END) != 0)
        return -1;
    end = ftell(rf->loose);
    if (fseek(rf->loose, cur, SEEK_SET) != 0) return -1;
    return end;
}

size_t rb4_fread(void *dst, size_t size, size_t nmemb,
                 Rb4File *rf)
{
    size_t want, got;
    long avail;
    if (!rf || !dst || size == 0 || nmemb == 0) return 0;
    if (!rf->pack)
        return fread(dst, size, nmemb, rf->loose);
    avail = (long)rf->size - rf->pos;
    if (avail <= 0) return 0;
    want = size * nmemb;
    if (want > (size_t)avail) want = (size_t)avail;
    if (rf->pack->file_pos != (long)rf->off + rf->pos) {
        if (fseek(rf->pack->f, (long)rf->off + rf->pos,
                  SEEK_SET) != 0) {
            rf->pack->file_pos = -1;
            return 0;
        }
        rf->pack->file_pos = (long)rf->off + rf->pos;
    }
    got = fread(dst, 1, want, rf->pack->f);
    rf->pos += (long)got;
    rf->pack->file_pos += (long)got;
    return got / size;
}

int rb4_fseek(Rb4File *rf, long offset, int whence)
{
    long np;
    if (!rf) return -1;
    if (!rf->pack) return fseek(rf->loose, offset, whence);
    if (whence == SEEK_SET) np = offset;
    else if (whence == SEEK_CUR) np = rf->pos + offset;
    else if (whence == SEEK_END) np = (long)rf->size + offset;
    else return -1;
    if (np < 0) return -1;
    if (np > (long)rf->size) np = (long)rf->size;
    rf->pos = np;
    return 0;
}

long rb4_ftell(Rb4File *rf)
{
    if (!rf) return -1;
    if (!rf->pack) return ftell(rf->loose);
    return rf->pos;
}

void rb4_fclose(Rb4File *rf)
{
    if (!rf) return;
    if (rf->loose) fclose(rf->loose);
    free(rf); /* pacote fica aberto p/ os proximos */
}

int rb4_file_exists(const char *path)
{
    Rb4File *rf = rb4_fopen(path);
    if (!rf) return 0;
    rb4_fclose(rf);
    return 1;
}
