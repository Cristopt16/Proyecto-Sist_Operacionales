# Proyecto-Sist_Operacionales

# LogPulse — Analizador Concurrente de Logs en Tiempo Real

Proyecto de Sistemas Operativos implementado en C++17 bajo arquitectura Productor–Consumidor sobre Linux/POSIX.

## Integrantes
* **Sebastian Cortes Parra** (`@IndioTactico`) — Generador de logs (`loggen`), parser de líneas, acumulador de métricas, lectura en vivo (`inotify` + rotación) y exportación a CSV.
* **Santiago Alvarez Torres** (`@santiagoalvarezt4-creator`) — Buffer acotado sincronizado (`mutex` + `condition_variable`), lectura por lotes (`mmap`/archivo) y gestión de hilos consumidores.
* **Cristian Daniel Fernandez Robayo** (`@Cristopt16`) — Interfaz CLI (`main`), manejo de señales POSIX (`SIGINT`/`SIGTERM`), vista en vivo / tablero y pruebas de rendimiento.

## Requisitos y Compilación
* **Sistema operativo:** Linux (o Windows con WSL2 / Ubuntu).
* **Compilador:** `g++` con soporte para C++17 y `pthread` (`build-essential`).

Para compilar ambos ejecutables (`logpulse` y `loggen`) sin advertencias:
```bash
make clean && make
