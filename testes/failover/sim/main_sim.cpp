#include "mesh_sim.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

static void imprimirUso(const char* prog) {
  std::cerr << "Uso: " << prog
            << " [--cenario <nome|all>] [--seed <N>] [--perda <0.0..1.0>]"
               " [--sf <7|10>] [--rodadas <N>] [--criterio <RSSI|Saltos>]\n";
}

int main(int argc, char* argv[]) {
  std::string cenario = "all";
  MeshSim::ParametrosSimulacao params;

  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (arg == "--cenario" && i + 1 < argc) {
      cenario = argv[++i];
    } else if (arg == "--seed" && i + 1 < argc) {
      params.seed = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
    } else if (arg == "--perda" && i + 1 < argc) {
      params.taxa_perda = std::strtod(argv[++i], nullptr);
      if (params.taxa_perda < 0.0) params.taxa_perda = 0.0;
      if (params.taxa_perda > 1.0) params.taxa_perda = 1.0;
    } else if (arg == "--sf" && i + 1 < argc) {
      int sf = std::atoi(argv[++i]);
      params.sf = static_cast<uint8_t>(sf >= 10 ? 10 : 7);
    } else if (arg == "--rodadas" && i + 1 < argc) {
      params.rodadas = std::atoi(argv[++i]);
      if (params.rodadas < 1) params.rodadas = 1;
    } else if (arg == "--criterio" && i + 1 < argc) {
      params.criterio = argv[++i];
    } else if (arg == "--help" || arg == "-h") {
      imprimirUso(argv[0]);
      return 0;
    } else {
      std::cerr << "Argumento invalido: " << arg << "\n";
      imprimirUso(argv[0]);
      return 2;
    }
  }

  if (cenario == "all") {
    std::vector<MeshSim::ResultadoCenario> resultados;
    for (const auto& nome : MeshSim::listarCenarios()) {
      resultados.push_back(MeshSim::executarCenario(nome, params));
    }
    std::cout << MeshSim::serializarListaResultadosJson(resultados) << "\n";
    return 0;
  }

  const auto disponiveis = MeshSim::listarCenarios();
  bool encontrado = false;
  for (const auto& nome : disponiveis) {
    if (nome == cenario) {
      encontrado = true;
      break;
    }
  }
  if (!encontrado) {
    std::cerr << "Cenario desconhecido: " << cenario << "\n";
    return 2;
  }

  auto res = MeshSim::executarCenario(cenario, params);
  std::cout << MeshSim::serializarResultadoJson(res) << "\n";
  return 0;
}
