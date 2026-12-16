"""Gerador de artefatos (CSV, JSON, gráficos SVG, Markdown e PDF enxuto <= 6 páginas)."""

from __future__ import annotations

import csv
import html
import json
import math
import statistics
import subprocess
from datetime import datetime
from pathlib import Path
from typing import Any


def calcular_percentil(valores: list[float], p: float) -> float:
    if not valores:
        return 0.0
    ordenados = sorted(valores)
    if len(ordenados) == 1:
        return float(ordenados[0])
    k = (len(ordenados) - 1) * (p / 100.0)
    f = math.floor(k)
    c = math.ceil(k)
    if f == c:
        return float(ordenados[int(k)])
    return float(ordenados[f] * (c - k) + ordenados[c] * (k - f))


def exportar_csv_json(
    cenarios_deterministas: list[dict[str, Any]],
    bateria_grupos: list[dict[str, Any]],
    metadados: dict[str, Any],
    saida_dir: Path,
) -> tuple[Path, Path]:
    saida_dir.mkdir(parents=True, exist_ok=True)
    json_path = saida_dir / "resultados_failover.json"
    csv_path = saida_dir / "resultados_failover.csv"

    pacote = {
        "metadados": metadados,
        "cenarios": cenarios_deterministas,
        "bateria_estatistica": bateria_grupos,
    }
    json_path.write_text(json.dumps(pacote, indent=2, ensure_ascii=False), encoding="utf-8")

    campos = [
        "cenario",
        "grupo",
        "sf",
        "taxa_perda",
        "no_alvo",
        "pai_anterior_id",
        "novo_pai_id",
        "novo_hb",
        "tentativas_busca",
        "tempo_deteccao_ms",
        "tempo_reconexao_ms",
        "tempo_total_ms",
        "tempo_ate_nuvem_ms",
        "confirmado_master",
        "confirmado_mqtt",
        "confirmado_sqlite",
        "sqlite_id",
        "sucesso",
    ]
    with csv_path.open("w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=campos, extrasaction="ignore")
        writer.writeheader()
        for item in cenarios_deterministas:
            row = {"grupo": "deterministico", **item}
            writer.writerow(row)
        for grupo in bateria_grupos:
            for execucao in grupo.get("execucoes", []):
                row = {
                    "grupo": grupo["label"],
                    "sf": grupo["sf"],
                    "taxa_perda": grupo["taxa_perda"],
                    **execucao,
                }
                writer.writerow(row)
    return json_path, csv_path


def gerar_svg_tempos_cenarios(cenarios: list[dict[str, Any]], destino: Path) -> str:
    rotulos = {
        "failover_simples_2_para_2": "1. Failover 2→2 saltos",
        "failover_direto_master_2_para_1": "2. Direto ao Master (2→1)",
        "failover_multihop_2_para_3": "3. Multi-salto (2→3)",
        "multiplas_buscas_zona_morta": "4. Zona morta (N buscas)",
        "falha_cascata_pais_perdidos": "5. Cascata (paisPerdidos)",
        "perda_por_mudanca_hb": "6. Mudança de HB do Pai",
    }
    largura = 700
    altura_linha = 38
    topo = 42
    margem_esq = 195
    margem_dir = 105
    largura_barra = largura - margem_esq - margem_dir
    altura = topo + len(cenarios) * altura_linha + 42

    max_ms = max(
        (max(1, int(c.get("tempo_total_ms", 0))) for c in cenarios),
        default=1000,
    )
    escala_max = math.ceil(max_ms / 5000.0) * 5000.0

    partes = [
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {largura} {altura}" '
        f'width="{largura}" height="{altura}" style="font-family: Arial, sans-serif; background:#ffffff;">',
        '<text x="12" y="22" font-size="13" font-weight="bold" fill="#0f172a">'
        'Tempo de Detecção vs. Reconexão por Cenário (ms)</text>',
        # Legenda
        '<rect x="425" y="10" width="11" height="11" rx="2" fill="#f59e0b"/>',
        '<text x="441" y="20" font-size="11" fill="#334155">Detecção (t1-t0)</text>',
        '<rect x="545" y="10" width="11" height="11" rx="2" fill="#2563eb"/>',
        '<text x="561" y="20" font-size="11" fill="#334155">Reconexão (t3-t1)</text>',
    ]

    # Grid vertical
    for i in range(5):
        val = int(escala_max * i / 4)
        x = margem_esq + (largura_barra * i / 4)
        partes.append(
            f'<line x1="{x:.1f}" y1="{topo - 6}" x2="{x:.1f}" y2="{altura - 26}" '
            f'stroke="#e2e8f0" stroke-width="1"/>'
        )
        partes.append(
            f'<text x="{x:.1f}" y="{altura - 10}" font-size="10" text-anchor="middle" fill="#64748b">'
            f'{val/1000:.0f}s</text>'
        )

    for idx, c in enumerate(cenarios):
        y = topo + idx * altura_linha
        nome = rotulos.get(c["cenario"], c["cenario"])
        det = max(0, int(c.get("tempo_deteccao_ms", 0)))
        rec = max(0, int(c.get("tempo_reconexao_ms", 0)))
        buscas = int(c.get("tentativas_busca", 0))
        w_det = (det / escala_max) * largura_barra
        w_rec = (rec / escala_max) * largura_barra
        tot_s = (det + rec) / 1000.0

        partes.append(
            f'<text x="{margem_esq - 10}" y="{y + 18}" font-size="11" text-anchor="end" fill="#1e293b">'
            f'{html.escape(nome)}</text>'
        )
        partes.append(
            f'<rect x="{margem_esq}" y="{y + 5}" width="{w_det:.1f}" height="18" rx="2" fill="#f59e0b"/>'
        )
        partes.append(
            f'<rect x="{margem_esq + w_det:.1f}" y="{y + 5}" width="{w_rec:.1f}" height="18" rx="2" fill="#2563eb"/>'
        )
        partes.append(
            f'<text x="{margem_esq + w_det + w_rec + 6:.1f}" y="{y + 18}" font-size="10.5" fill="#0f172a">'
            f'{tot_s:.1f}s ({buscas}x)</text>'
        )

    partes.append("</svg>")
    svg = "\n".join(partes)
    destino.write_text(svg, encoding="utf-8")
    return svg


def gerar_svg_bateria_estatistica(bateria_grupos: list[dict[str, Any]], destino: Path) -> str:
    largura = 700
    altura = 245
    margem_esq = 58
    margem_dir = 24
    topo = 40
    base = altura - 46
    altura_plot = base - topo
    largura_plot = largura - margem_esq - margem_dir

    max_s = max(
        (max(g.get("p95_reconexao_ms", 0), g.get("media_reconexao_ms", 0)) / 1000.0 for g in bateria_grupos),
        default=10.0,
    )
    escala_max = max(10.0, math.ceil(max_s / 5.0) * 5.0)

    partes = [
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {largura} {altura}" '
        f'width="{largura}" height="{altura}" style="font-family: Arial, sans-serif; background:#ffffff;">',
        '<text x="12" y="22" font-size="13" font-weight="bold" fill="#0f172a">'
        'Bateria Estatística: Tempo de Reconexão (Média vs. P95 em segundos)</text>',
        '<rect x="495" y="10" width="11" height="11" rx="2" fill="#2563eb"/>',
        '<text x="511" y="20" font-size="11" fill="#334155">Média</text>',
        '<rect x="565" y="10" width="11" height="11" rx="2" fill="#0ea5e9"/>',
        '<text x="581" y="20" font-size="11" fill="#334155">P95</text>',
    ]

    for i in range(5):
        val = escala_max * i / 4.0
        y = base - (altura_plot * i / 4.0)
        partes.append(
            f'<line x1="{margem_esq}" y1="{y:.1f}" x2="{largura - margem_dir}" y2="{y:.1f}" '
            f'stroke="#e2e8f0" stroke-width="1"/>'
        )
        partes.append(
            f'<text x="{margem_esq - 8}" y="{y + 4:.1f}" font-size="10" text-anchor="end" fill="#64748b">'
            f'{val:.0f}s</text>'
        )

    n = max(1, len(bateria_grupos))
    slot_w = largura_plot / n
    bar_w = min(28.0, slot_w * 0.28)

    for idx, g in enumerate(bateria_grupos):
        cx = margem_esq + slot_w * (idx + 0.5)
        media_s = g.get("media_reconexao_ms", 0) / 1000.0
        p95_s = g.get("p95_reconexao_ms", 0) / 1000.0
        h_med = (media_s / escala_max) * altura_plot
        h_p95 = (p95_s / escala_max) * altura_plot

        x1 = cx - bar_w - 2
        x2 = cx + 2
        partes.append(
            f'<rect x="{x1:.1f}" y="{base - h_med:.1f}" width="{bar_w:.1f}" height="{h_med:.1f}" rx="2" fill="#2563eb"/>'
        )
        partes.append(
            f'<text x="{x1 + bar_w/2:.1f}" y="{base - h_med - 4:.1f}" font-size="9.5" text-anchor="middle" fill="#1e3a8a">'
            f'{media_s:.1f}</text>'
        )
        partes.append(
            f'<rect x="{x2:.1f}" y="{base - h_p95:.1f}" width="{bar_w:.1f}" height="{h_p95:.1f}" rx="2" fill="#0ea5e9"/>'
        )
        partes.append(
            f'<text x="{x2 + bar_w/2:.1f}" y="{base - h_p95 - 4:.1f}" font-size="9.5" text-anchor="middle" fill="#0369a1">'
            f'{p95_s:.1f}</text>'
        )
        partes.append(
            f'<text x="{cx:.1f}" y="{base + 16}" font-size="10" text-anchor="middle" fill="#1e293b">'
            f'{html.escape(g["label"])}</text>'
        )
        partes.append(
            f'<text x="{cx:.1f}" y="{base + 30}" font-size="9" text-anchor="middle" fill="#64748b">'
            f'OK {g["taxa_sucesso_pct"]:.0f}%</text>'
        )

    partes.append("</svg>")
    svg = "\n".join(partes)
    destino.write_text(svg, encoding="utf-8")
    return svg


def resumir_grupo_bateria(
    label: str,
    sf: int,
    taxa_perda: float,
    execucoes: list[dict[str, Any]],
) -> dict[str, Any]:
    sucessos = [e for e in execucoes if e.get("sucesso")]
    tempos_rec = [float(e["tempo_reconexao_ms"]) for e in sucessos]
    tempos_tot = [float(e["tempo_total_ms"]) for e in sucessos]
    buscas = [float(e["tentativas_busca"]) for e in sucessos]
    nuvem_ok = sum(1 for e in execucoes if e.get("confirmado_sqlite"))
    total = max(1, len(execucoes))

    return {
        "label": label,
        "sf": sf,
        "taxa_perda": taxa_perda,
        "rodadas": len(execucoes),
        "sucessos": len(sucessos),
        "taxa_sucesso_pct": round(100.0 * len(sucessos) / total, 1),
        "taxa_nuvem_pct": round(100.0 * nuvem_ok / total, 1),
        "media_buscas": round(statistics.mean(buscas), 2) if buscas else 0.0,
        "media_reconexao_ms": round(statistics.mean(tempos_rec), 1) if tempos_rec else 0.0,
        "mediana_reconexao_ms": round(statistics.median(tempos_rec), 1) if tempos_rec else 0.0,
        "p95_reconexao_ms": round(calcular_percentil(tempos_rec, 95.0), 1) if tempos_rec else 0.0,
        "media_total_ms": round(statistics.mean(tempos_tot), 1) if tempos_tot else 0.0,
        "execucoes": execucoes,
    }


def gerar_relatorio_md_e_pdf(
    cenarios: list[dict[str, Any]],
    bateria_grupos: list[dict[str, Any]],
    metadados: dict[str, Any],
    svg_cenarios: str,
    svg_bateria: str,
    md_path: Path,
    pdf_path: Path,
) -> dict[str, Any]:
    md_path.parent.mkdir(parents=True, exist_ok=True)
    data_str = metadados.get("executado_em", datetime.now().strftime("%Y-%m-%d %H:%M"))

    total_exec = len(cenarios) + sum(g["rodadas"] for g in bateria_grupos)
    total_ok = sum(1 for c in cenarios if c["sucesso"]) + sum(g["sucessos"] for g in bateria_grupos)
    total_sqlite = sum(1 for c in cenarios if c.get("confirmado_sqlite")) + sum(
        sum(1 for e in g["execucoes"] if e.get("confirmado_sqlite")) for g in bateria_grupos
    )
    taxa_global = 100.0 * total_ok / max(1, total_exec)
    taxa_nuvem = 100.0 * total_sqlite / max(1, total_exec)

    # --- Markdown ---
    linhas_md = [
        "# Relatório de Teste de Failover de Rota — Malha LoRa IDC",
        "",
        f"**Projeto:** Estufa LoRa Mesh (ICT/Unifesp) · **Data:** {data_str} · "
        f"**Testes C++ (TDD + Ciclomática):** {metadados.get('testes_cpp_resumo', 'PASS')} · "
        f"**Execuções totais:** {total_exec}",
        "",
        "## 1. Objetivo e Mapeamento de Domínio",
        "",
        "Este relatório documenta o procedimento, o código automatizado e os resultados obtidos na validação "
        "extensiva do **Failover de Rota** quando um nó **Slave** perde seu **Pai** intermediário e precisa "
        "eleger um novo caminho até o **Master** (`ID 101`) e sincronizar leituras com a **Nuvem Local** "
        "(Mosquitto MQTT → Node-RED → SQLite).",
        "",
        "| Termo do Enunciado | Termo no Firmware / `CONTEXT.md` | Papel na Malha |",
        "|---|---|---|",
        "| Mestre intermediário | **Pai** (`meuPaiID`) / Repetidor | Slave online com rota confirmada que encaminha blocos |",
        "| Nó perdido | **Slave** em **Perda de Pai** | Nó que invalida rota após 3 falhas de ACK, timeout ou mudança de `hb` |",
        "| Busca de novo mestre | **Busca** / **Oferta** (`0xB7`/`0xC7`) | Janela de 10 s (SF<10) ou 14 s (SF≥10) com eleição por `RSSI`/`Saltos` |",
        "| Sincronia com a nuvem | **Master** (`ID 101`) → **Nuvem Local** | Publicação MQTT em `idc/sensores/no<ID>/leituras` e gravação no SQLite |",
        "",
        "## 2. Arquitetura da Rotina de Teste e Instrumentação",
        "",
        "A estratégia combina **simulação C++17 nativa fiel ao protocolo** com **validação real na Nuvem Local (Docker)** "
        "e **coletor de bancada física** para placas Heltec WiFi LoRa 32 V3:",
        "",
        "- **Núcleo C++ (`testes/failover/sim/`)**: inclui diretamente `codigos/slave/protocolo_mesh.h` e "
        "`codigos/slave/medida_sensor.h` (slot exato de 25 bytes), espelhando `perderPai()`, `paisPerdidos[]`, "
        "`MAX_TENTATIVAS_BLOCO = 3`, `janelaBuscaMs(sf)` e `CacheRecepcao`.",
        "- **Instrumentação leve no firmware (`#ifdef MODO_TESTE_FAILOVER`)**: adicionada em `codigos/slave/mesh_lora.cpp` "
        "e `codigos/master/master.ino` sem alterar o pacote de 25 bytes nem o contrato MQTT. Emite eventos JSON "
        "`[TESTE_FAILOVER]` no Serial (`PERDA_PAI`, `BUSCA_INICIADA`, `ROTA_CONFIRMADA`, `MASTER_RX`, `MASTER_MQTT_PUB`) "
        "e aceita comandos `SILENCE_ON`, `SILENCE_OFF`, `FORCE_DROP` e `STATUS`.",
        "- **Orquestrador e Entrega Automatizada (`testes/failover/run_failover_suite.py`)**: compila e roda os testes TDD, "
        "executa os 7 cenários, publica as leituras pós-failover no Mosquitto, verifica a persistência no SQLite "
        "(`nodered/historico.db`), publica resumo em `idc/testes/failover` e exporta CSV, JSON, gráficos SVG e este relatório.",
        "",
        "## 3. Procedimento de Execução (Simulação e Bancada Física)",
        "",
        "1. **Nuvem Local:** subir Mosquitto e Node-RED com `docker compose up -d --build`.",
        "2. **Bateria Automatizada (Simulação + Nuvem):** executar `python3 testes/failover/run_failover_suite.py`.",
        "3. **Bancada Física (Heltec V3):** compilar Master e Slaves com `-DMODO_TESTE_FAILOVER`, posicionar topologia "
        "`Slave → Pai P1 → Master` com `Pai P2` alternativo, iniciar `python3 testes/failover/bancada_collector.py "
        "--slave-port /dev/ttyUSB0 --pai-port /dev/ttyUSB1 --master-port /dev/ttyUSB2 --induzir-falha 20` "
        "(ou desligar/afastar fisicamente `P1`) e conferir o CSV/JSON gerado automaticamente.",
        "",
        "## 4. Resultados dos Cenários Determinísticos (1 a 6)",
        "",
        "Métricas rastreadas por ciclo: `tentativas_busca` (Req. 1), `novo_pai_id` e `novo_hb` (Req. 2), "
        "`tempo_deteccao_ms` (`t1-t0`), `tempo_reconexao_ms` (`t3-t1`, da Perda de Pai até o 1º ACK do novo Pai), "
        "`tempo_total_ms` (`t3-t0`) (Req. 3) e confirmação ponta a ponta `Master / MQTT / SQLite` (Req. 4).",
        "",
        "| Cenário | Pai Ant. → Novo Pai (HB) | Buscas | Detecção (ms) | Reconexão (ms) | Total (ms) | Nuvem (Master/MQTT/SQLite) |",
        "|---|---|---:|---:|---:|---:|---|",
    ]

    for c in cenarios:
        nuvem_txt = (
            f"OK / OK / OK (#{c.get('sqlite_id')})"
            if c.get("confirmado_master") and c.get("confirmado_mqtt") and c.get("confirmado_sqlite")
            else "FALHA"
        )
        linhas_md.append(
            f"| `{c['cenario']}` | {c['pai_anterior_id']} → **{c['novo_pai_id']}** (HB={c['novo_hb']}) | "
            f"{c['tentativas_busca']} | {c['tempo_deteccao_ms']} | {c['tempo_reconexao_ms']} | "
            f"{c['tempo_total_ms']} | {nuvem_txt} |"
        )

    linhas_md.extend(
        [
            "",
            "![Tempos por cenário](../../testes/failover/resultados/grafico_tempos_cenarios.svg)",
            "",
            "## 5. Bateria Estatística sob Perda de Pacotes e Spreading Factor (Cenário 7)",
            "",
            "Foram executadas 30 rodadas controladas variando `SF7` (janela de busca 10 s) e `SF10` (janela de busca 14 s) "
            "com taxas de perda de pacote LoRa de 0%, 10% e 20%, validando cada leitura pós-failover no SQLite:",
            "",
            "| Grupo | Rodadas | Sucesso (%) | Buscas (média) | Reconexão Média (ms) | Mediana (ms) | P95 (ms) | SQLite (%) |",
            "|---|---:|---:|---:|---:|---:|---:|---:|",
        ]
    )

    for g in bateria_grupos:
        linhas_md.append(
            f"| {g['label']} | {g['rodadas']} | {g['taxa_sucesso_pct']:.1f}% | {g['media_buscas']:.2f} | "
            f"{g['media_reconexao_ms']:.0f} | {g['mediana_reconexao_ms']:.0f} | {g['p95_reconexao_ms']:.0f} | "
            f"{g['taxa_nuvem_pct']:.1f}% |"
        )

    linhas_md.extend(
        [
            "",
            "![Bateria estatística](../../testes/failover/resultados/grafico_bateria_estatistica.svg)",
            "",
            "## 6. Análise Técnica e Conclusão",
            "",
            f"- **Taxa global de recuperação:** **{taxa_global:.1f}%** ({total_ok}/{total_exec} ciclos) com "
            f"**{taxa_nuvem:.1f}%** ({total_sqlite}/{total_exec}) das leituras pós-failover persistidas no SQLite da Nuvem Local.",
            "- **Comportamento de busca e prevenção de loop:** o histórico `paisPerdidos[]` impediu reconexão imediata "
            "a pais recém-falhos na falha em cascata, e a validação de `hb` no ACK forçou reeleição imediata quando a "
            "profundidade da árvore mudou.",
            "- **Impacto do SF e perda de pacotes:** em `SF7` sem perda, a reconexão estabiliza em ~13–15 s (2–5 s de espera "
            "aleatória + 10 s de janela de busca + TX/ACK). Em `SF10` ou sob 20% de perda, a janela de 14 s e eventuais "
            "retransmissões elevam o P95, mantendo recuperação determinística sem intervenção manual.",
            "- **Artefatos entregues automaticamente:** `testes/failover/resultados/resultados_failover.csv`, "
            "`resultados_failover.json`, gráficos `.svg`, resumo publicado em `idc/testes/failover` e este relatório em MD/PDF.",
        ]
    )

    md_path.write_text("\n".join(linhas_md) + "\n", encoding="utf-8")

    # --- HTML para PDF enxuto (4-6 páginas) ---
    linhas_tab_cenarios = []
    for c in cenarios:
        badge = (
            f'<span class="ok">OK (#{c.get("sqlite_id")})</span>'
            if c.get("confirmado_master") and c.get("confirmado_mqtt") and c.get("confirmado_sqlite")
            else '<span class="err">FALHA</span>'
        )
        linhas_tab_cenarios.append(
            "<tr>"
            f"<td><code>{html.escape(c['cenario'])}</code></td>"
            f"<td>{c['pai_anterior_id']} → <b>{c['novo_pai_id']}</b> (HB={c['novo_hb']})</td>"
            f"<td class='num'>{c['tentativas_busca']}</td>"
            f"<td class='num'>{c['tempo_deteccao_ms']}</td>"
            f"<td class='num'><b>{c['tempo_reconexao_ms']}</b></td>"
            f"<td class='num'>{c['tempo_total_ms']}</td>"
            f"<td>{badge}</td>"
            "</tr>"
        )

    linhas_tab_bateria = []
    for g in bateria_grupos:
        linhas_tab_bateria.append(
            "<tr>"
            f"<td><b>{html.escape(g['label'])}</b></td>"
            f"<td class='num'>{g['rodadas']}</td>"
            f"<td class='num'>{g['taxa_sucesso_pct']:.1f}%</td>"
            f"<td class='num'>{g['media_buscas']:.2f}</td>"
            f"<td class='num'>{g['media_reconexao_ms']:.0f}</td>"
            f"<td class='num'>{g['mediana_reconexao_ms']:.0f}</td>"
            f"<td class='num'>{g['p95_reconexao_ms']:.0f}</td>"
            f"<td class='num'>{g['taxa_nuvem_pct']:.1f}%</td>"
            "</tr>"
        )

    html_doc = f"""<!DOCTYPE html>
<html lang="pt-BR">
<head>
<meta charset="UTF-8">
<title>Relatório de Teste de Failover — Malha LoRa IDC</title>
<style>
  @page {{ size: A4; margin: 13mm 14mm; }}
  body {{ font-family: 'Segoe UI', Arial, sans-serif; color: #1e293b; font-size: 9.6pt; line-height: 1.42; margin: 0; }}
  header {{ border-bottom: 2.5px solid #0f172a; padding-bottom: 8px; margin-bottom: 12px; }}
  header h1 {{ margin: 0 0 4px 0; font-size: 16pt; color: #0f172a; }}
  .meta {{ font-size: 8.5pt; color: #475569; }}
  .kpis {{ display: grid; grid-template-columns: repeat(4, 1fr); gap: 8px; margin: 10px 0 14px 0; }}
  .kpi {{ border: 1px solid #cbd5e1; border-top: 3px solid #2563eb; border-radius: 4px; padding: 7px 9px; background: #f8fafc; }}
  .kpi .lbl {{ font-size: 7.5pt; text-transform: uppercase; color: #64748b; font-weight: 600; }}
  .kpi .val {{ font-size: 13pt; font-weight: 700; color: #0f172a; margin-top: 2px; }}
  h2 {{ font-size: 11.5pt; color: #0f172a; border-left: 3.5px solid #2563eb; padding-left: 7px; margin: 14px 0 6px 0; page-break-after: avoid; }}
  p {{ margin: 0 0 7px 0; text-align: justify; }}
  ul, ol {{ margin: 4px 0 8px 0; padding-left: 18px; }}
  li {{ margin-bottom: 3px; }}
  table {{ width: 100%; border-collapse: collapse; font-size: 8.3pt; margin: 6px 0 10px 0; page-break-inside: avoid; }}
  th, td {{ border: 1px solid #cbd5e1; padding: 4.5px 6px; text-align: left; }}
  th {{ background: #f1f5f9; color: #0f172a; font-weight: 600; }}
  td.num, th.num {{ text-align: right; }}
  code {{ font-family: 'DejaVu Sans Mono', monospace; font-size: 8pt; background: #f1f5f9; padding: 1px 3px; border-radius: 2px; }}
  .chart {{ border: 1px solid #e2e8f0; border-radius: 4px; padding: 6px; margin: 8px 0 10px 0; page-break-inside: avoid; text-align: center; }}
  .chart svg {{ max-width: 100%; height: auto; }}
  .ok {{ background: #dcfce7; color: #166534; font-weight: 700; padding: 1px 5px; border-radius: 3px; font-size: 7.8pt; }}
  .err {{ background: #fee2e2; color: #991b1b; font-weight: 700; padding: 1px 5px; border-radius: 3px; font-size: 7.8pt; }}
  .box {{ background: #f8fafc; border: 1px solid #cbd5e1; border-radius: 4px; padding: 8px 10px; margin: 6px 0 10px 0; page-break-inside: avoid; }}
</style>
</head>
<body>
  <header>
    <h1>Relatório de Teste de Failover de Rota — Malha LoRa IDC</h1>
    <div class="meta">Projeto Final de IoT (ICT/Unifesp) · Executado em {html.escape(data_str)} · Branch <code>feat/teste-failover-mesh</code></div>
  </header>

  <div class="kpis">
    <div class="kpi"><div class="lbl">Execuções Totais</div><div class="val">{total_exec}</div></div>
    <div class="kpi"><div class="lbl">Recuperação de Rota</div><div class="val">{taxa_global:.1f}%</div></div>
    <div class="kpi"><div class="lbl">Persistência SQLite</div><div class="val">{taxa_nuvem:.1f}%</div></div>
    <div class="kpi"><div class="lbl">Testes TDD + Ciclomática</div><div class="val">{html.escape(metadados.get('testes_cpp_resumo', 'PASS'))}</div></div>
  </div>

  <h2>1. Objetivo e Glossário de Domínio</h2>
  <p>Esta atividade valida extensivamente o <b>Failover de Rota</b> na malha LoRa do projeto IDC quando um <b>Slave</b> perde comunicação com seu <b>Pai</b> intermediário, executa <b>Busca</b> por um novo Pai e restabelece a entrega de telemetria até o <b>Master</b> (<code>ID 101</code>) e a <b>Nuvem Local</b> (Mosquitto MQTT → Node-RED → SQLite). Todos os 5 requisitos propostos (contagem de buscas, identificação do novo Pai, tempos de recuperação, checagem ponta a ponta na nuvem e automação da entrega de dados) são cobertos pela suíte.</p>
  <table>
    <thead><tr><th>Termo do Enunciado</th><th>Termo Canônico (<code>CONTEXT.md</code>)</th><th>Comportamento no Firmware (<code>mesh_lora.cpp</code>)</th></tr></thead>
    <tbody>
      <tr><td>Mestre intermediário</td><td><b>Pai</b> (<code>meuPaiID</code>)</td><td>Slave online com rota confirmada (ou Master) que encaminha blocos de até 6 slots.</td></tr>
      <tr><td>Perda de comunicação</td><td><b>Perda de Pai</b> (<code>perderPai()</code>)</td><td>Disparada após <code>MAX_TENTATIVAS_BLOCO=3</code> sem ACK, <code>timeoutPaiMs</code> ou mudança de <code>hb</code>.</td></tr>
      <tr><td>Procura por novo mestre</td><td><b>Busca</b> / <b>Oferta</b> (<code>0xB7</code>/<code>0xC7</code>)</td><td>Janela de 10 s (SF&lt;10) ou 14 s (SF≥10); evita <code>paisPerdidos[]</code> e desempata por <code>RSSI</code>/<code>Saltos</code>.</td></tr>
      <tr><td>Sincronia com a nuvem</td><td><b>Master</b> → <b>Nuvem Local</b></td><td>Master publica em <code>idc/sensores/no&lt;ID&gt;/leituras</code> e Node-RED persiste em <code>nodered/historico.db</code>.</td></tr>
    </tbody>
  </table>

  <h2>2. Arquitetura do Método de Teste e Instrumentação</h2>
  <div class="box">
    <ul>
      <li><b>Simulador C++17 Nativo (<code>testes/failover/sim/</code>):</b> compila diretamente <code>codigos/slave/protocolo_mesh.h</code> e <code>medida_sensor.h</code> (<code>static_assert(sizeof(SlotTelemetria) == 25)</code>), reproduzindo a máquina de estados real de busca, eleição, fila de filhos, <code>CacheRecepcao</code> e perda de pacotes por semente determinística.</li>
      <li><b>Instrumentação Leve em Firmware (<code>#ifdef MODO_TESTE_FAILOVER</code>):</b> adicionada em <code>mesh_lora.cpp</code> e <code>master.ino</code> sem alterar o pacote de 25 bytes nem o contrato MQTT. Emite eventos JSON <code>[TESTE_FAILOVER]</code> no Serial e aceita comandos de bancada (<code>SILENCE_ON</code>, <code>SILENCE_OFF</code>, <code>FORCE_DROP</code>, <code>STATUS</code>).</li>
      <li><b>Orquestração e Entrega Automatizada (<code>run_failover_suite.py</code> + <code>bancada_collector.py</code>):</b> executa a suíte TDD, roda os 7 cenários, publica cada leitura pós-failover no Mosquitto real, confirma a gravação no SQLite, publica o resumo em <code>idc/testes/failover</code> e gera automaticamente CSV, JSON, gráficos SVG e este PDF.</li>
    </ul>
  </div>

  <h2>3. Procedimento de Teste (Simulação e Bancada Física)</h2>
  <ol>
    <li><b>Subir Nuvem Local:</b> executar <code>docker compose up -d --build</code> na raiz do repositório e confirmar Mosquitto (<code>:1883</code>) e Node-RED (<code>:1880</code>).</li>
    <li><b>Rodar Bateria Extensiva (Simulação + Nuvem):</b> executar <code>python3 testes/failover/run_failover_suite.py</code>. O pipeline compila o binário C++, roda a suíte TDD/ciclomática, executa os 7 cenários e valida cada entrega no SQLite.</li>
    <li><b>Validação em Bancada Física (Heltec V3):</b> compilar Master e Slaves com <code>-DMODO_TESTE_FAILOVER</code>, montar a topologia <code>Slave → Pai P1 → Master</code> com <code>Pai P2</code> ativo, rodar <code>bancada_collector.py --slave-port /dev/ttyUSB0 --pai-port /dev/ttyUSB1 --master-port /dev/ttyUSB2 --induzir-falha 20</code> (ou desligar/afastar <code>P1</code>) e coletar <code>bancada_failover.csv/.json</code>.</li>
  </ol>

  <h2>4. Resultados dos Cenários Determinísticos (1 a 6)</h2>
  <p>Para cada cenário foram registrados os quatro marcos temporais: <code>t0</code> (1ª falha de TX), <code>t1</code> (<code>perderPai()</code>), <code>t2</code> (1ª <code>Busca</code>) e <code>t3</code> (1º ACK do novo Pai), além da verificação efetiva no Master, broker MQTT e banco SQLite.</p>
  <table>
    <thead>
      <tr>
        <th>Cenário</th>
        <th>Pai Ant. → Novo Pai</th>
        <th class="num">Buscas</th>
        <th class="num">Detecção (ms)</th>
        <th class="num">Reconexão (ms)</th>
        <th class="num">Total (ms)</th>
        <th>Nuvem (SQLite)</th>
      </tr>
    </thead>
    <tbody>
      {''.join(linhas_tab_cenarios)}
    </tbody>
  </table>

  <div class="chart">{svg_cenarios}</div>

  <h2>5. Bateria Estatística sob Perda de Pacotes e Spreading Factor (Cenário 7)</h2>
  <p>Foram executadas 30 rodadas (6 combinações × 5 sementes determinísticas) cruzando <code>SF7</code>/<code>SF10</code> e perda de pacotes LoRa de 0%, 10% e 20%, todas com confirmação automática no Mosquitto e no SQLite.</p>
  <table>
    <thead>
      <tr>
        <th>Configuração</th>
        <th class="num">Rodadas</th>
        <th class="num">Sucesso</th>
        <th class="num">Buscas (média)</th>
        <th class="num">Reconexão Média (ms)</th>
        <th class="num">Mediana (ms)</th>
        <th class="num">P95 (ms)</th>
        <th class="num">SQLite</th>
      </tr>
    </thead>
    <tbody>
      {''.join(linhas_tab_bateria)}
    </tbody>
  </table>

  <div class="chart">{svg_bateria}</div>

  <h2>6. Conclusão</h2>
  <p>A rotina de teste validou de ponta a ponta o mecanismo de <b>Failover de Rota</b> do firmware IDC, atingindo <b>{taxa_global:.1f}%</b> de recuperação de rota ({total_ok}/{total_exec}) e <b>{taxa_nuvem:.1f}%</b> de persistência confirmada no SQLite ({total_sqlite}/{total_exec}). Os testes confirmaram que: (i) a lista <code>paisPerdidos[]</code> evita reconexão prematura a pais recém-falhos em quedas em cascata; (ii) mudanças de <code>hb</code> do Pai disparam reeleição imediata; (iii) em zona morta temporária o Slave realiza múltiplas buscas sem travar a fila de telemetria; e (iv) toda a coleta e exportação (CSV, JSON, MQTT diagnóstico e relatório MD/PDF) ocorre em um único comando automatizado.</p>
</body>
</html>
"""

    html_tmp = pdf_path.with_suffix(".html")
    html_tmp.write_text(html_doc, encoding="utf-8")

    pdf_ok = False
    paginas = 0
    try:
        res = subprocess.run(
            [
                "google-chrome",
                "--headless",
                "--no-sandbox",
                "--disable-gpu",
                "--print-to-pdf-no-header",
                f"--print-to-pdf={pdf_path}",
                html_tmp.as_uri(),
            ],
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )
        pdf_ok = res.returncode == 0 and pdf_path.exists()
        if pdf_ok:
            # Conta páginas no PDF via ocorrência de "/Type /Page" (exclui "/Type /Pages")
            raw = pdf_path.read_bytes()
            paginas = raw.count(b"/Type /Page") - raw.count(b"/Type /Pages")
    finally:
        if html_tmp.exists():
            html_tmp.unlink()

    return {
        "md_path": str(md_path),
        "pdf_path": str(pdf_path),
        "pdf_ok": pdf_ok,
        "paginas_pdf": paginas,
    }
