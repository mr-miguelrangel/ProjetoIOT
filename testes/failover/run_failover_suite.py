#!/usr/bin/env python3
"""Orquestrador ponta a ponta da rotina de teste de Failover de Rota (Malha LoRa IDC).

Executa em um único comando:
1. Compilação C++17 (test_mesh_sim e sim_runner) reutilizando protocolo_mesh.h;
2. Execução dos testes TDD + Cobertura Ciclomática em C++;
3. Validação da stack Docker (Mosquitto + Node-RED + SQLite);
4. Execução dos 6 cenários determinísticos + bateria estatística (30 rodadas: SF7/SF10 x 0%/10%/20%);
5. Publicação das leituras pós-failover no Mosquitto e checagem de persistência no SQLite;
6. Exportação automatizada: CSV, JSON, gráficos SVG, tópico MQTT `idc/testes/failover` e relatório MD+PDF.
"""

from __future__ import annotations

import json
import subprocess
import sys
from datetime import datetime
from pathlib import Path
from typing import Any

from nuvem_validator import (
    DEFAULT_DB_PATH,
    REPO_ROOT,
    docker_compose_ativo,
    publicar_resumo_failover,
    validar_entrega_nuvem,
)
from relatorio_gen import (
    exportar_csv_json,
    gerar_relatorio_md_e_pdf,
    gerar_svg_bateria_estatistica,
    gerar_svg_tempos_cenarios,
    resumir_grupo_bateria,
)

FAILOVER_DIR = Path(__file__).resolve().parent
SIM_DIR = FAILOVER_DIR / "sim"
RESULTADOS_DIR = FAILOVER_DIR / "resultados"
RELATORIO_DIR = REPO_ROOT / "docs" / "relatorio"


def compilar_simulador() -> tuple[Path, Path]:
    bin_test = SIM_DIR / "test_mesh_sim"
    bin_runner = SIM_DIR / "sim_runner"
    flags = ["-std=c++17", "-O2", "-Wall", "-Wextra"]

    print("[1/6] Compilando simulador C++17 e suíte TDD...")
    subprocess.run(
        ["g++", *flags, str(SIM_DIR / "mesh_sim.cpp"), str(SIM_DIR / "test_mesh_sim.cpp"), "-o", str(bin_test)],
        check=True,
    )
    subprocess.run(
        ["g++", *flags, str(SIM_DIR / "mesh_sim.cpp"), str(SIM_DIR / "main_sim.cpp"), "-o", str(bin_runner)],
        check=True,
    )
    return bin_test, bin_runner


def executar_testes_cpp(bin_test: Path) -> str:
    print("[2/6] Executando testes C++ (TDD + Cyclomatic Coverage)...")
    res = subprocess.run([str(bin_test)], capture_output=True, text=True, check=True)
    linhas = [ln.strip() for ln in res.stdout.splitlines() if ln.strip()]
    passaram = sum(1 for ln in linhas if ln.startswith("[PASS]"))
    falharam = sum(1 for ln in linhas if ln.startswith("[FAIL]"))
    total = passaram + falharam
    resumo = f"{passaram}/{total} PASS" if total > 0 else "PASS"
    print(f"      -> {resumo}")
    return resumo


def garantir_nuvem_local() -> bool:
    import time
    import urllib.request

    print("[3/6] Verificando Nuvem Local (Docker Mosquitto + Node-RED)...")
    if not docker_compose_ativo(REPO_ROOT):
        print("      -> Subindo containers via docker compose up -d...")
        res = subprocess.run(["docker", "compose", "up", "-d"], cwd=str(REPO_ROOT), check=False)
        if res.returncode != 0 or not docker_compose_ativo(REPO_ROOT):
            return False
    else:
        print("      -> Containers mosquitto e nodered já estão ativos.")

    # Aguarda Node-RED concluir boot do flow e criar/abrir o SQLite
    limite = time.monotonic() + 20.0
    while time.monotonic() < limite:
        try:
            with urllib.request.urlopen("http://localhost:1880", timeout=2) as resp:
                if resp.status == 200 and DEFAULT_DB_PATH.exists():
                    return True
        except Exception:
            pass
        time.sleep(0.5)
    return docker_compose_ativo(REPO_ROOT)


def rodar_sim_json(bin_runner: Path, args: list[str]) -> dict[str, Any]:
    res = subprocess.run([str(bin_runner), *args], capture_output=True, text=True, check=True)
    return json.loads(res.stdout)


def enriquecer_com_nuvem(registro: dict[str, Any], nuvem_ativa: bool) -> dict[str, Any]:
    item = dict(registro)
    if nuvem_ativa and item.get("confirmado_master") and item.get("sucesso"):
        val = validar_entrega_nuvem(
            id_no=int(item["no_alvo"]),
            temperatura=float(item.get("ultima_temperatura", 24.5)),
            umidade=float(item.get("ultima_umidade", 60.0)),
            rssi=int(item.get("ultimo_rssi", -82)),
            repo_root=REPO_ROOT,
            db_path=DEFAULT_DB_PATH,
        )
        item.update(val)
        lat = val.get("latencia_nuvem_ms")
        item["tempo_ate_nuvem_ms"] = (
            int(item.get("tempo_reconexao_ms", 0)) + int(lat) if lat is not None else None
        )
    else:
        item["confirmado_mqtt"] = False
        item["confirmado_sqlite"] = False
        item["sqlite_id"] = None
        item["tempo_ate_nuvem_ms"] = None
    return item


def main() -> int:
    bin_test, bin_runner = compilar_simulador()
    resumo_cpp = executar_testes_cpp(bin_test)
    nuvem_ativa = garantir_nuvem_local()

    print("[4/6] Executando cenários determinísticos (1 a 6) + validação na Nuvem Local...")
    cenarios_nomes = [
        "failover_simples_2_para_2",
        "failover_direto_master_2_para_1",
        "failover_multihop_2_para_3",
        "multiplas_buscas_zona_morta",
        "falha_cascata_pais_perdidos",
        "perda_por_mudanca_hb",
    ]
    cenarios_resultados: list[dict[str, Any]] = []
    for idx, nome in enumerate(cenarios_nomes, start=1):
        dado = rodar_sim_json(bin_runner, ["--cenario", nome, "--seed", str(100 + idx), "--perda", "0.0", "--sf", "7"])
        fail = dict(dado.get("failover", dado))
        fail["cenario"] = dado.get("nome", nome)
        fail.setdefault("no_alvo", 1)
        reg = enriquecer_com_nuvem(fail, nuvem_ativa)
        reg["sf"] = 7
        reg["taxa_perda"] = 0.0
        cenarios_resultados.append(reg)
        print(
            f"      -> {nome}: novo_pai={reg['novo_pai_id']} buscas={reg['tentativas_busca']} "
            f"rec={reg['tempo_reconexao_ms']}ms sqlite={reg['confirmado_sqlite']}"
        )

    print("[5/6] Executando bateria estatística (Cenário 7: 30 rodadas, SF7/SF10 x 0%/10%/20%)...")
    combinacoes = [
        ("SF7 / 0%", 7, 0.0),
        ("SF7 / 10%", 7, 0.10),
        ("SF7 / 20%", 7, 0.20),
        ("SF10 / 0%", 10, 0.0),
        ("SF10 / 10%", 10, 0.10),
        ("SF10 / 20%", 10, 0.20),
    ]
    bateria_grupos: list[dict[str, Any]] = []
    for idx, (label, sf, perda) in enumerate(combinacoes):
        dado = rodar_sim_json(
            bin_runner,
            [
                "--cenario",
                "bateria_estatistica",
                "--seed",
                str(1000 + idx * 100),
                "--perda",
                str(perda),
                "--sf",
                str(sf),
                "--rodadas",
                "5",
            ],
        )
        execucoes_raw = dado.get("rodadas_detalhe", [])
        execucoes = []
        for r in execucoes_raw:
            item = dict(r)
            item["cenario"] = "bateria_estatistica"
            item.setdefault("no_alvo", 1)
            execucoes.append(enriquecer_com_nuvem(item, nuvem_ativa))
        grupo = resumir_grupo_bateria(label, sf, perda, execucoes)
        bateria_grupos.append(grupo)
        print(
            f"      -> {label}: sucesso={grupo['taxa_sucesso_pct']}% "
            f"media={grupo['media_reconexao_ms']}ms p95={grupo['p95_reconexao_ms']}ms "
            f"sqlite={grupo['taxa_nuvem_pct']}%"
        )

    print("[6/6] Exportando CSV, JSON, gráficos SVG, tópico MQTT e relatório MD/PDF...")
    metadados = {
        "executado_em": datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
        "testes_cpp_resumo": resumo_cpp,
        "nuvem_ativa": nuvem_ativa,
    }
    json_path, csv_path = exportar_csv_json(cenarios_resultados, bateria_grupos, metadados, RESULTADOS_DIR)
    svg_cenarios = gerar_svg_tempos_cenarios(cenarios_resultados, RESULTADOS_DIR / "grafico_tempos_cenarios.svg")
    svg_bateria = gerar_svg_bateria_estatistica(bateria_grupos, RESULTADOS_DIR / "grafico_bateria_estatistica.svg")

    rel = gerar_relatorio_md_e_pdf(
        cenarios=cenarios_resultados,
        bateria_grupos=bateria_grupos,
        metadados=metadados,
        svg_cenarios=svg_cenarios,
        svg_bateria=svg_bateria,
        md_path=RELATORIO_DIR / "Relatorio_Teste_Failover.md",
        pdf_path=RELATORIO_DIR / "Relatorio_Teste_Failover.pdf",
    )

    if nuvem_ativa:
        publicar_resumo_failover(
            {
                "executado_em": metadados["executado_em"],
                "cenarios_ok": sum(1 for c in cenarios_resultados if c["sucesso"]),
                "cenarios_total": len(cenarios_resultados),
                "bateria_ok": sum(g["sucessos"] for g in bateria_grupos),
                "bateria_total": sum(g["rodadas"] for g in bateria_grupos),
                "sqlite_ok": sum(1 for c in cenarios_resultados if c.get("confirmado_sqlite"))
                + sum(sum(1 for e in g["execucoes"] if e.get("confirmado_sqlite")) for g in bateria_grupos),
            },
            repo_root=REPO_ROOT,
        )

    print(f"\nConcluído!")
    print(f"  JSON:      {json_path}")
    print(f"  CSV:       {csv_path}")
    print(f"  Markdown:  {rel['md_path']}")
    print(f"  PDF:       {rel['pdf_path']} (ok={rel['pdf_ok']}, páginas={rel['paginas_pdf']})")
    return 0 if rel["pdf_ok"] and 1 <= rel["paginas_pdf"] <= 10 else 1


if __name__ == "__main__":
    sys.exit(main())
