"""Validador de sincronia com a Nuvem Local (Mosquitto MQTT + Node-RED + SQLite)."""

from __future__ import annotations

import json
import sqlite3
import subprocess
import time
from datetime import datetime, timezone
from pathlib import Path
from typing import Any


REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_DB_PATH = REPO_ROOT / "nodered" / "historico.db"


def iso_utc_agora() -> str:
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%S.%f")[:-3] + "Z"


def docker_compose_ativo(repo_root: Path = REPO_ROOT) -> bool:
    try:
        res = subprocess.run(
            ["docker", "compose", "ps", "--services", "--filter", "status=running"],
            cwd=str(repo_root),
            capture_output=True,
            text=True,
            timeout=10,
            check=False,
        )
        servicos = {linha.strip() for linha in res.stdout.splitlines() if linha.strip()}
        return {"mosquitto", "nodered"}.issubset(servicos)
    except Exception:
        return False


def publicar_mqtt(
    topico: str,
    payload: str,
    retain: bool = False,
    repo_root: Path = REPO_ROOT,
) -> bool:
    cmd = [
        "docker",
        "compose",
        "exec",
        "-T",
        "mosquitto",
        "mosquitto_pub",
        "-h",
        "localhost",
        "-t",
        topico,
        "-m",
        payload,
    ]
    if retain:
        cmd.append("-r")
    res = subprocess.run(
        cmd,
        cwd=str(repo_root),
        capture_output=True,
        text=True,
        timeout=10,
        check=False,
    )
    return res.returncode == 0


def publicar_leitura_no(
    id_no: int,
    temperatura: float,
    umidade: float,
    rssi: int,
    repo_root: Path = REPO_ROOT,
) -> tuple[bool, str, str]:
    topico = f"idc/sensores/no{id_no}/leituras"
    payload = json.dumps(
        {
            "temperatura": round(float(temperatura), 1),
            "umidade": round(float(umidade), 1),
            "rssi": int(rssi),
        },
        separators=(",", ":"),
    )
    ok = publicar_mqtt(topico, payload, retain=False, repo_root=repo_root)
    return ok, topico, payload


def verificar_persistencia_sqlite(
    id_no: int,
    temperatura: float,
    umidade: float,
    desde_iso: str,
    db_path: Path = DEFAULT_DB_PATH,
    timeout_s: float = 8.0,
    intervalo_s: float = 0.25,
) -> dict[str, Any]:
    """Aguarda a leitura do nó aparecer na tabela `leituras` do SQLite do Node-RED."""
    inicio = time.monotonic()
    chave_no = f"no{id_no}"
    temp_alvo = round(float(temperatura), 1)
    umid_alvo = round(float(umidade), 1)

    while time.monotonic() - inicio <= timeout_s:
        if db_path.exists():
            try:
                conn = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True, timeout=2.0)
                try:
                    row = conn.execute(
                        """
                        SELECT id, temperatura, umidade, rssi, recebido_em
                        FROM leituras
                        WHERE id_no = ?
                          AND recebido_em >= ?
                          AND ABS(temperatura - ?) < 0.05
                          AND ABS(umidade - ?) < 0.05
                        ORDER BY id DESC
                        LIMIT 1
                        """,
                        (chave_no, desde_iso, temp_alvo, umid_alvo),
                    ).fetchone()
                finally:
                    conn.close()
                if row is not None:
                    latencia_ms = int((time.monotonic() - inicio) * 1000)
                    return {
                        "confirmado_sqlite": True,
                        "sqlite_id": int(row[0]),
                        "recebido_em": str(row[4]),
                        "latencia_nuvem_ms": latencia_ms,
                    }
            except sqlite3.Error:
                pass
        time.sleep(intervalo_s)

    return {
        "confirmado_sqlite": False,
        "sqlite_id": None,
        "recebido_em": None,
        "latencia_nuvem_ms": None,
    }


def validar_entrega_nuvem(
    id_no: int,
    temperatura: float,
    umidade: float,
    rssi: int,
    repo_root: Path = REPO_ROOT,
    db_path: Path = DEFAULT_DB_PATH,
    timeout_s: float = 8.0,
) -> dict[str, Any]:
    """Publica a leitura pós-failover no Mosquitto e valida gravação no SQLite via Node-RED."""
    desde_iso = iso_utc_agora()
    pub_ok, topico, payload = publicar_leitura_no(
        id_no=id_no,
        temperatura=temperatura,
        umidade=umidade,
        rssi=rssi,
        repo_root=repo_root,
    )
    if not pub_ok:
        return {
            "confirmado_mqtt": False,
            "confirmado_sqlite": False,
            "sqlite_id": None,
            "recebido_em": None,
            "latencia_nuvem_ms": None,
            "topico": topico,
            "payload": payload,
        }

    sqlite_res = verificar_persistencia_sqlite(
        id_no=id_no,
        temperatura=temperatura,
        umidade=umidade,
        desde_iso=desde_iso,
        db_path=db_path,
        timeout_s=timeout_s,
    )
    return {
        "confirmado_mqtt": True,
        "topico": topico,
        "payload": payload,
        **sqlite_res,
    }


def publicar_resumo_failover(
    resumo: dict[str, Any],
    repo_root: Path = REPO_ROOT,
) -> bool:
    """Publica resumo consolidado da bateria de testes no tópico de diagnóstico."""
    payload = json.dumps(resumo, ensure_ascii=False, separators=(",", ":"))
    return publicar_mqtt("idc/testes/failover", payload, retain=True, repo_root=repo_root)
