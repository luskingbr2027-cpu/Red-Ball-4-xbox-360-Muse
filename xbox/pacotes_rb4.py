"""v247: junta os dados do jogo em 4 pacotes .pak.

Lucas: 1121 arquivos demoram para passar ao pendrive.
Os mesmos itens validados pelos package_v247*.py vao
para dados-sprites.pak / dados-fases.pak /
dados-audio.pak / dados-cenas.pak na raiz da pasta do
jogo; o motor (motor/src/rb4_pack.inc) le cada arquivo
de dentro do pacote, byte a byte igual ao solto.

Formato RB4P: cabecalho 16 bytes ("RB4P", versao=1 u32
BE, nº entradas u32 BE, bytes do indice u32 BE), indice
(u16 BE nome_len, nome relativo, u32 BE offset, u32 BE
tamanho) e dados crus concatenados, entradas ordenadas
por nome. verificar_pacote relê o .pak e compara SHA-256
de cada entrada com o arquivo de origem (nada some).
"""
import hashlib
import pathlib
import struct

CATEGORIAS = (
    ("redball4/assets/", "dados-sprites.pak"),
    ("levels/", "dados-fases.pak"),
    ("redball4/audio/", "dados-audio.pak"),
    ("redball4/cenas/", "dados-cenas.pak"),
)
PACOTES = tuple(pak for _, pak in CATEGORIAS)


def categoria(rel):
    for prefixo, pak in CATEGORIAS:
        if rel.startswith(prefixo):
            return pak
    raise ValueError(f"sem categoria de pacote: {rel}")


def agrupar(itens):
    """itens [(origem, rel)] -> {pak: [(origem, rel)] ordenado}."""
    grupos = {pak: [] for pak in PACOTES}
    for origem, rel in itens:
        grupos[categoria(rel)].append((origem, rel))
    for pak in grupos:
        grupos[pak].sort(key=lambda t: t[1])
        if not grupos[pak]:
            raise ValueError(f"pacote vazio: {pak}")
    return grupos


def escrever_pacote(destino, entradas):
    """Escreve o .pak em destino (pathlib.Path). Retorna bytes."""
    indice = bytearray()
    offset = 0
    tamanhos = []
    for origem, rel in entradas:
        tamanho = origem.stat().st_size
        tamanhos.append(tamanho)
        nome = rel.encode("utf-8")
        indice += struct.pack(">H", len(nome)) + nome
        indice += struct.pack(">II", 0, tamanho)  # offset abaixo
    base = 16 + len(indice)
    # Preenche offsets reais no indice ja montado.
    at = 0
    for (origem, rel), tamanho in zip(entradas, tamanhos):
        nlen = struct.unpack(">H", indice[at:at + 2])[0]
        at += 2 + nlen
        struct.pack_into(">I", indice, at, base + offset)
        at += 8
        offset += tamanho
    with open(destino, "wb") as f:
        f.write(b"RB4P" + struct.pack(">III", 1, len(entradas),
                                       len(indice)))
        f.write(indice)
        for origem, rel in entradas:
            with open(origem, "rb") as src:
                while True:
                    bloco = src.read(1048576)
                    if not bloco:
                        break
                    f.write(bloco)
    return base + offset


def ler_indice(caminho):
    """[(nome, offset, tamanho)] de um .pak; ValueError se ruim."""
    with open(caminho, "rb") as f:
        hdr = f.read(16)
        if len(hdr) != 16 or hdr[:4] != b"RB4P":
            raise ValueError(f"{caminho}: sem cabecalho RB4P")
        versao, count, idx_bytes = struct.unpack(">III", hdr[4:16])
        if versao != 1 or count == 0 or count > 4096:
            raise ValueError(f"{caminho}: versao/contagem ruim")
        idx = f.read(idx_bytes)
        if len(idx) != idx_bytes:
            raise ValueError(f"{caminho}: indice truncado")
    entradas = []
    at = 0
    for _ in range(count):
        nlen = struct.unpack(">H", idx[at:at + 2])[0]
        at += 2
        nome = idx[at:at + nlen].decode("utf-8")
        at += nlen
        off, tamanho = struct.unpack(">II", idx[at:at + 8])
        at += 8
        entradas.append((nome, off, tamanho))
    if at != idx_bytes:
        raise ValueError(f"{caminho}: indice nao fecha")
    return entradas


def _sha256_fatia(f, offset, tamanho):
    h = hashlib.sha256()
    f.seek(offset)
    resta = tamanho
    while resta > 0:
        bloco = f.read(min(1048576, resta))
        if not bloco:
            break
        h.update(bloco)
        resta -= len(bloco)
    if resta != 0:
        raise ValueError("fatia truncada no pacote")
    return h.digest()


def _sha256_arquivo(caminho):
    h = hashlib.sha256()
    with open(caminho, "rb") as f:
        while True:
            bloco = f.read(1048576)
            if not bloco:
                break
            h.update(bloco)
    return h.digest()


def verificar_pacote(caminho, entradas):
    """Confere indice == entradas e SHA-256 de cada fatia
    == arquivo de origem. Retorna lista de erros."""
    erros = []
    try:
        indice = ler_indice(caminho)
    except (OSError, ValueError, struct.error) as e:
        return [str(e)]
    esperado = [(rel, origem.stat().st_size)
                for origem, rel in entradas]
    achado = [(nome, tamanho) for nome, _, tamanho in indice]
    if achado != esperado:
        erros.append(f"{caminho.name}: indice difere dos itens "
                     f"({len(achado)} x {len(esperado)} entradas)")
        return erros
    with open(caminho, "rb") as f:
        for (origem, rel), (nome, off, tamanho) in \
                zip(entradas, indice):
            try:
                if _sha256_fatia(f, off, tamanho) != \
                        _sha256_arquivo(origem):
                    erros.append(f"{caminho.name}:{rel} difere "
                                 "do arquivo de origem")
            except ValueError as e:
                erros.append(f"{caminho.name}:{rel}: {e}")
    return erros
