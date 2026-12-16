"""Testes unitários e [Cyclomatic Coverage] do coletor de bancada e gerador de relatório."""

from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from bancada_collector import agregar_eventos_failover, extrair_evento_linha, salvar_resultados_bancada
from relatorio_gen import calcular_percentil, resumir_grupo_bateria


class TestBancadaCollector(unittest.TestCase):
    def test_ciclo_completo_com_multiplas_buscas_e_master(self) -> None:
        linhas = [
            "[MESH] Log comum ignorado",
            '[TESTE_FAILOVER] {"evento":"PERDA_PAI","no":1,"pai_anterior":2,"t_ms":15000,"t0_ms":3000}',
            '[TESTE_FAILOVER] {"evento":"BUSCA_INICIADA","no":1,"tentativa":1,"total_buscas":1,"busca_id":11,"t_ms":18000}',
            '[TESTE_FAILOVER] {"evento":"BUSCA_INICIADA","no":1,"tentativa":2,"total_buscas":2,"busca_id":12,"t_ms":32000}',
            '[TESTE_FAILOVER] {"evento":"ROTA_CONFIRMADA","no":1,"pai_anterior":2,"novo_pai":3,"novo_hb":2,"rssi":-78,"tentativas_busca":2,"t_ms":43000,"tempo_reconexao_ms":28000,"tempo_total_ms":40000}',
            '[TESTE_FAILOVER] {"evento":"MASTER_RX","no":1,"remetente":3,"hb":2,"rssi":-75,"temp":25.4,"umid":61.2,"revisao":100,"t_ms":45000}',
            '[TESTE_FAILOVER] {"evento":"MASTER_MQTT_PUB","no":1,"t_ms":45100}',
        ]
        eventos = [ev for ln in linhas if (ev := extrair_evento_linha(ln)) is not None]
        ciclos = agregar_eventos_failover(eventos)
        self.assertEqual(len(ciclos), 1)
        c = ciclos[0]
        self.assertEqual(c["pai_anterior_id"], 2)
        self.assertEqual(c["novo_pai_id"], 3)
        self.assertEqual(c["tentativas_busca"], 2)
        self.assertEqual(c["tempo_deteccao_ms"], 12000)
        self.assertEqual(c["tempo_reconexao_ms"], 28000)
        self.assertEqual(c["tempo_total_ms"], 40000)
        self.assertTrue(c["confirmado_master"])
        self.assertTrue(c["confirmado_mqtt"])
        self.assertTrue(c["sucesso"])


class TestCyclomaticCoveragePipeline(unittest.TestCase):
    """[Cyclomatic Coverage] bancada_collector / relatorio_gen"""

    def test_extrair_evento_linha_bordas(self) -> None:
        self.assertIsNone(extrair_evento_linha(""))
        self.assertIsNone(extrair_evento_linha("[TESTE_FAILOVER] texto_nao_json"))
        self.assertIsNone(extrair_evento_linha("[TESTE_FAILOVER] {json_quebrado"))
        self.assertIsNone(extrair_evento_linha('[TESTE_FAILOVER] {"sem_chave_evento":1}'))
        self.assertEqual(
            extrair_evento_linha('[TESTE_FAILOVER] {"evento":"STATUS","no":1}'),
            {"evento": "STATUS", "no": 1},
        )

    def test_agregar_eventos_incompletos_e_sem_no(self) -> None:
        eventos = [
            {"evento": "PERDA_PAI"},  # sem campo "no" -> ignorado
            {"evento": "BUSCA_INICIADA", "no": 9, "tentativa": 1, "t_ms": 100},  # sem PERDA_PAI prévio
            {"evento": "PERDA_PAI", "no": 5, "pai_anterior": 2, "t_ms": 500, "t0_ms": 0},
            {"evento": "BUSCA_INICIADA", "no": 5, "tentativa": 1, "t_ms": 800},
        ]
        ciclos = agregar_eventos_failover(eventos)
        self.assertEqual(len(ciclos), 1)
        self.assertFalse(ciclos[0]["sucesso"])
        self.assertEqual(ciclos[0]["tentativas_busca"], 1)
        self.assertEqual(ciclos[0]["tempo_deteccao_ms"], 0)

    def test_percentil_e_resumo_bateria_bordas(self) -> None:
        self.assertEqual(calcular_percentil([], 95), 0.0)
        self.assertEqual(calcular_percentil([42.0], 95), 42.0)
        self.assertAlmostEqual(calcular_percentil([10.0, 20.0, 30.0, 40.0], 50), 25.0)
        self.assertAlmostEqual(calcular_percentil([10.0, 20.0, 30.0, 40.0], 100), 40.0)

        vazio = resumir_grupo_bateria("vazio", 7, 1.0, [])
        self.assertEqual(vazio["taxa_sucesso_pct"], 0.0)
        self.assertEqual(vazio["media_reconexao_ms"], 0.0)

    def test_salvar_resultados_bancada(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            j, c = salvar_resultados_bancada([{"cenario": "bancada_fisica", "no_alvo": 1, "sucesso": True}], Path(tmp))
            self.assertTrue(j.exists())
            self.assertTrue(c.exists())


if __name__ == "__main__":
    unittest.main()
