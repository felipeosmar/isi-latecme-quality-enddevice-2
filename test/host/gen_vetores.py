#!/usr/bin/env python3
"""Gera vetores_contrato.h a partir de vetores_contrato.json (so biblioteca padrao).

O JSON e copia identica de tests/fuota/vetores_contrato.json do repositorio
isi-iot-platform. Nao edite o JSON aqui: copie de la.
"""
import json
import sys
from pathlib import Path


def c_bytes(hexa: str) -> str:
    dados = bytes.fromhex(hexa)
    if not dados:
        return "{ 0 }"
    return "{ " + ", ".join(f"0x{b:02x}" for b in dados) + " }"


def main(origem: str, destino: str) -> None:
    v = json.loads(Path(origem).read_text())
    s = ["/* GERADO por gen_vetores.py a partir de vetores_contrato.json. Nao edite. */",
         "#ifndef VETORES_CONTRATO_H", "#define VETORES_CONTRATO_H",
         "#include <stddef.h>", "#include <stdint.h>", ""]

    cab = v["cabecalho_lfu1"]
    s += ["typedef struct { uint32_t tamanho_alvo; uint8_t digest_base[32];"
          " uint8_t digest_alvo[32]; uint8_t cabecalho[76]; } vetor_cabecalho_t;",
          f"#define N_CABECALHOS {len(cab)}",
          "static const vetor_cabecalho_t CABECALHOS[N_CABECALHOS] = {"]
    for c in cab:
        s.append(f"    {{ {c['tamanho_alvo']}u, {c_bytes(c['digest_base'])},"
                 f" {c_bytes(c['digest_alvo'])}, {c_bytes(c['cabecalho'])} }},")
    s += ["};", ""]

    val = v["relatorio_fport4"]["validos"]
    s += ["typedef struct { uint8_t payload[12]; uint8_t motivo; uint8_t resultado;"
          " uint8_t variante; uint8_t digest8[8]; } vetor_relatorio_t;",
          f"#define N_RELATORIOS {len(val)}",
          "static const vetor_relatorio_t RELATORIOS[N_RELATORIOS] = {"]
    for r in val:
        s.append(f"    {{ {c_bytes(r['payload'])}, {r['motivo']}, {r['resultado']},"
                 f" {r['variante']}, {c_bytes(r['digest8'])} }},")
    s += ["};", ""]

    inv = v["relatorio_fport4"]["invalidos"]
    s += ["typedef struct { size_t len; uint8_t payload[16]; } vetor_invalido_t;",
          f"#define N_INVALIDOS {len(inv)}",
          "static const vetor_invalido_t INVALIDOS[N_INVALIDOS] = {"]
    for h in inv:
        s.append(f"    {{ {len(h) // 2}, {c_bytes(h)} }},")
    s += ["};", ""]

    k = v["chaves_e_mic"]
    for nome in ("gen_app_key", "mc_root_key", "mc_ke_key", "mc_addr_le", "mc_key_encrypted",
                 "mc_key", "mc_app_s_key", "mc_nwk_s_key", "data_block_int_key",
                 "mc_group_setup_req", "frag_session_setup_req", "mc_class_c_session_req",
                 "descriptor", "mic", "pacote"):
        dados = bytes.fromhex(k[nome])
        s.append(f"static const uint8_t V_{nome.upper()}[{len(dados)}] = {c_bytes(k[nome])};")
    for nome in ("session_cnt", "nb_frag", "frag_size", "padding"):
        s.append(f"#define V_{nome.upper()} {k[nome]}")
    s += ["", "#endif /* VETORES_CONTRATO_H */", ""]
    Path(destino).write_text("\n".join(s))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
