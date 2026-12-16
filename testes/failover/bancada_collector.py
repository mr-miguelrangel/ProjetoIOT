"""Coletor de bancada física (USB Serial + MQTT/SQLite) para placas Heltec V3.

Lê linhas estruturadas `[TESTE_FAILOVER] {...}` emitidas pelos firmwares compilados
com `-DMODO_TESTE_FAILOVER`, opcionalmente injeta falhas controladas (`SILENCE_ON` /
`FORCE_DROP`) e consolida cada ciclo de Failover de Rota no mesmo formato JSON/CSV
da suíte de simulação.
"""

from __future__ import annotations

import argparse
import csv
import json
import sys
import time
from pathlib import Path
from typing import Any, Iterable

from nuvem_validator import DEFAULT_DB_PATH, iso_utc_agora, verificar_persistencia_sqlite

PREFIXO_EVENTO = "[TESTE_FAILOVER]"


def extrair_evento_linha(linha: str) -> dict[str, Any] | None:
    """Extrai o dicionário JSON de uma linha Serial contendo `[TESTE_FAILOVER]`."""
    idx = linha.find(PREFIXO_EVENTO)
    if idx < 0:
        return None
    corpo = linha[idx + len(PREFIXO_EVENTO) :].strip()
    if not corpo.startswith("{"):
        return None
    try:
        dado = json.loads(corpo)
        return dado if isinstance(dado, dict) and "evento" in dado else None
    except json.JSONDecodeError:
        return None


def agregar_eventos_failover(eventos: Iterable[dict[str, Any]]) -> list[dict[str, Any]]:
    """Correlaciona PERDA_PAI -> BUSCA_INICIADA* -> ROTA_CONFIRMADA -> MASTER_RX/MQTT."""
    ciclos_abertos: dict[int, dict[str, Any]] = {}
    ciclos_fechados: list[dict[str, Any]] = []
    ultimo_fechado_por_no: dict[int, dict[str, Any]] = {}

    for ev in eventos:
        tipo = ev.get("evento")
        no = ev.get("no")
        if no is None:
            continue
        no_id = int(no)

        if tipo == "PERDA_PAI":
            t1 = int(ev.get("t_ms", 0))
            t0 = int(ev.get("t0_ms", t1) or t1)
            ciclos_abertos[no_id] = {
                "cenario": "bancada_fisica",
                "no_alvo": no_id,
                "pai_anterior_id": int(ev.get("pai_anterior", 65535)),
                "novo_pai_id": 65535,
                "novo_hb": 0,
                "tentativas_busca": 0,
                "t0_falha_ms": t0,
                "t1_perda_ms": t1,
                "t2_primeira_busca_ms": 0,
                "t3_confirmacao_ms": 0,
                "tempo_deteccao_ms": max(0, t1 - t0),
                "tempo_reconexao_ms": 0,
                "tempo_total_ms": 0,
                "confirmado_master": False,
                "confirmado_mqtt": False,
                "confirmado_sqlite": False,
                "ultima_temperatura": None,
                "ultima_umidade": None,
                "ultimo_rssi": None,
                "sucesso": False,
            }
        elif tipo == "BUSCA_INICIADA" and no_id in ciclos_abertos:
            c = ciclos_abertos[no_id]
            c["tentativas_busca"] = max(c["tentativas_busca"] + 1, int(ev.get("tentativa", 0)))
            if c["t2_primeira_busca_ms"] == 0:
                c["t2_primeira_busca_ms"] = int(ev.get("t_ms", 0))
        elif tipo == "ROTA_CONFIRMADA" and no_id in ciclos_abertos:
            c = ciclos_abertos.pop(no_id)
            t3 = int(ev.get("t_ms", 0))
            c["novo_pai_id"] = int(ev.get("novo_pai", 65535))
            c["novo_hb"] = int(ev.get("novo_hb", 0))
            c["ultimo_rssi"] = int(ev.get("rssi", 0))
            if int(ev.get("tentativas_busca", 0)) > 0:
                c["tentativas_busca"] = int(ev["tentativas_busca"])
            c["t3_confirmacao_ms"] = t3
            c["tempo_reconexao_ms"] = int(ev.get("tempo_reconexao_ms", max(0, t3 - c["t1_perda_ms"])))
            c["tempo_total_ms"] = int(ev.get("tempo_total_ms", max(0, t3 - c["t0_falha_ms"])))
            c["sucesso"] = True
            ciclos_fechados.append(c)
            ultimo_fechado_por_no[no_id] = c
        elif tipo == "MASTER_RX" and no_id in ultimo_fechado_por_no:
            c = ultimo_fechado_por_no[no_id]
            c["confirmado_master"] = True
            c["ultima_temperatura"] = ev.get("temp")
            c["ultima_umidade"] = ev.get("umid")
            c["ultimo_rssi"] = ev.get("rssi", c["ultimo_rssi"])
        elif tipo == "MASTER_MQTT_PUB" and no_id in ultimo_fechado_por_no:
            ultimo_fechado_por_no[no_id]["confirmado_mqtt"] = True

    # Inclui ciclos que não fecharam (para rastrear falhas de reconexão)
    for c in ciclos_abertos.values():
        ciclos_fechados.append(c)
    return ciclos_fechados


def salvar_resultados_bancada(ciclos: list[dict[str, Any]], saida_dir: Path) -> tuple[Path, Path]:
    saida_dir.mkdir(parents=True, exist_ok=True)
    json_path = saida_dir / "bancada_failover.json"
    csv_path = saida_dir / "bancada_failover.csv"

    json_path.write_text(json.dumps(ciclos, indent=2, ensure_ascii=False), encoding="utf-8")
    campos = [
        "cenario",
        "no_alvo",
        "pai_anterior_id",
        "novo_pai_id",
        "novo_hb",
        "tentativas_busca",
        "tempo_deteccao_ms",
        "tempo_reconexao_ms",
        "tempo_total_ms",
        "confirmado_master",
        "confirmado_mqtt",
        "confirmado_sqlite",
        "sucesso",
    ]
    with csv_path.open("w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=campos, extrasaction="ignore")
        w.writeheader()
        for c in ciclos:
            w.writerow(c)
    return json_path, csv_path


def coletar_serial(
    slave_port: str,
    master_port: str | None,
    pai_port: str | None,
    baudrate: int,
    duracao_s: float,
    induzir_falha_s: float | None,
    db_path: Path,
) -> list[dict[str, Any]]:
    import serial  # type: ignore

    portas = [serial.Serial(slave_port, baudrate, timeout=0.1)]
    if master_port:
        portas.append(serial.Serial(master_port, baudrate, timeout=0.1))
    pai_ser = serial.Serial(pai_port, baudrate, timeout=0.1) if pai_port else None

    eventos: list[dict[str, Any]] = []
    inicio = time.monotonic()
    desde_iso = iso_utc_agora()
    falha_disparada = False

    try:
        while time.monotonic() - inicio < duracao_s:
            if induzir_falha_s is not None and not falha_disparada and time.monotonic() - inicio >= induzir_falha_s:
                if pai_ser is not None:
                    pai_ser.write(b"SILENCE_ON\n")
                else:
                    portas[0].write(b"FORCE_DROP\n")
                falha_disparada = True

            for ser in portas:
                raw = ser.readline()
                if not raw:
                    continue
                linha = raw.decode("utf-8", errors="replace").strip()
                ev = extrair_evento_linha(linha)
                if ev:
                    eventos.append(ev)
                    print(f"[BANCADA] {ev}", flush=True)
    finally:
        if pai_ser is not None:
            pai_ser.write(b"SILENCE_OFF\n")
            pai_ser.close()
        for ser in portas:
            ser.close()

    ciclos = agregar_eventos_failover(eventos)
    for c in ciclos:
        if c.get("ultima_temperatura") is not None and c.get("ultima_umidade") is not None:
            res_sq = verificar_persistencia_sqlite(
                id_no=int(c["no_alvo"]),
                temperatura=float(c["ultima_temperatura"]),
                umidade=float(c["ultima_umidade"]),
                desde_iso=desde_iso,
                db_path=db_path,
                timeout_s=5.0,
            )
            c.update(res_sq)
    return ciclos


def main() -> int:
    parser = argparse.ArgumentParser(description="Coletor de bancada para Failover de Rota (Heltec V3).")
    parser.add_argument("--from-log", type=Path, help="Processar arquivo de log Serial gravado.")
    parser.add_argument("--slave-port", help="Porta Serial do Slave alvo (ex.: /dev/ttyUSB0).")
    parser.add_argument("--master-port", help="Porta Serial do Master (opcional).")
    parser.add_argument("--pai-port", help="Porta Serial do Pai intermediário para SILENCE_ON (opcional).")
    parser.add_argument("--baudrate", type=int, default=115200)
    parser.add_argument("--duracao", type=float, default=120.0, help="Duração da captura em segundos.")
    parser.add_argument("--induzir-falha", type=float, default=None, help="Instante (s) para enviar SILENCE_ON/FORCE_DROP.")
    parser.add_argument("--db", type=Path, default=DEFAULT_DB_PATH)
    parser.add_argument("--out", type=Path, default=Path(__file__).resolve().parent / "resultados")
    args = parser.parse_args()

    if args.from_log:
        linhas = args.from_log.read_text(encoding="utf-8").splitlines()
        eventos = [ev for ln in linhas if (ev := extrair_evento_linha(ln)) is not None]
        ciclos = agregar_eventos_failover(eventos)
    elif args.slave_port:
        ciclos = coletar_serial(
            slave_port=args.slave_port,
            master_port=args.master_port,
            pai_port=args.pai_port,
            baudrate=args.baudrate,
            duracao_s=args.duracao,
            induzir_falha_s=args.induzir_falha,
            db_path=args.db,
        )
    else:
        parser.error("Informe --from-log <arquivo> ou --slave-port <porta>.")
        return 2

    json_path, csv_path = salvar_resultados_bancada(ciclos, args.out)
    print(f"Ciclos coletados: {len(ciclos)} -> {json_path} | {csv_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
