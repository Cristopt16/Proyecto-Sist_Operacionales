#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$ROOT_DIR"

LOG_FILE="logs/access.log"
CSV_IO="docs/resultados_mmap_vs_read.csv"
CSV_HILOS="docs/resultados_hilos.csv"
REPETICIONES=3
HILOS_LISTA=(1 2 4 8)

mkdir -p logs docs

echo "================================================================"
echo " LogPulse - Suite Experimental Fase 2 (Integrante 2)"
echo "================================================================"

NUCLEOS_LOGICOS="$(nproc)"
MODELO_CPU="$(awk -F': ' '/^model name/{print $2; exit}' /proc/cpuinfo)"
if [[ -z "$MODELO_CPU" ]]; then
    MODELO_CPU="$(awk -F': ' '/^Hardware/{print $2; exit}' /proc/cpuinfo)"
fi
if [[ -z "$MODELO_CPU" ]]; then
    MODELO_CPU="Desconocido"
fi

NUCLEOS_FISICOS="$(awk '
    /^physical id/ { phys = $NF }
    /^core id/     { core = $NF; seen[phys ":" core] = 1 }
    END {
        count = 0
        for (k in seen) count++
        print count
    }
' /proc/cpuinfo)"
if [[ -z "$NUCLEOS_FISICOS" || "$NUCLEOS_FISICOS" -eq 0 ]]; then
    NUCLEOS_FISICOS="$(awk -F': ' '/^cpu cores/{print $2; exit}' /proc/cpuinfo)"
fi
if [[ -z "$NUCLEOS_FISICOS" ]]; then
    NUCLEOS_FISICOS="$NUCLEOS_LOGICOS"
fi

echo "CPU:              $MODELO_CPU"
echo "Nucleos fisicos:  $NUCLEOS_FISICOS"
echo "Nucleos logicos:  $NUCLEOS_LOGICOS"
echo ""

if [[ ! -x ./logpulse || ! -x ./bench_logpulse || ! -x ./loggen ]]; then
    echo "Compilando binarios necesarios..."
    make all
fi

if [[ ! -f "$LOG_FILE" ]]; then
    echo "No se encontro $LOG_FILE; generando 1,000,000 de lineas..."
    ./loggen -n 1000000 "$LOG_FILE"
fi

LINEAS_ARCHIVO="$(wc -l < "$LOG_FILE")"
echo "Archivo de prueba: $LOG_FILE ($LINEAS_ARCHIVO lineas)"
echo ""

echo "--- Experimento 1: mmap() vs read() ---"
./bench_logpulse --csv "$CSV_IO" "$LOG_FILE"
echo "Guardado en: $CSV_IO"
echo ""

echo "--- Experimento 2: Escalabilidad por hilos (N = 1, 2, 4, 8; $REPETICIONES reps) ---"
printf "hilos,rep1_s,rep2_s,rep3_s,tiempo_promedio_s,lineas_totales,lineas_por_s,speedup\n" > "$CSV_HILOS"

printf "%-8s %12s %12s %12s %14s %15s %10s\n" \
    "Hilos" "Rep 1 (s)" "Rep 2 (s)" "Rep 3 (s)" "Promedio (s)" "Lineas/s" "Speedup"
printf "%s\n" "-----------------------------------------------------------------------------------------"

TIEMPO_BASE=""

for n in "${HILOS_LISTA[@]}"; do
    tiempos=()
    lineas_totales=0

    for ((rep = 1; rep <= REPETICIONES; ++rep)); do
        salida="$(./logpulse -m lote -t "$n" "$LOG_FILE")"
        t_rep="$(printf "%s\n" "$salida" | awk '/^Tiempo:/ {print $2}')"
        l_rep="$(printf "%s\n" "$salida" | awk '/^Lineas totales:/ {print $3}')"

        if [[ -z "$t_rep" || -z "$l_rep" ]]; then
            echo "Error: no se pudo extraer el tiempo o las lineas de ./logpulse (-t $n, rep $rep)" >&2
            exit 1
        fi

        tiempos+=("$t_rep")
        lineas_totales="$l_rep"
    done

    t_prom="$(awk -v t1="${tiempos[0]}" -v t2="${tiempos[1]}" -v t3="${tiempos[2]}" \
        'BEGIN { printf "%.6f", (t1 + t2 + t3) / 3.0 }')"

    if [[ -z "$TIEMPO_BASE" ]]; then
        TIEMPO_BASE="$t_prom"
    fi

    lps="$(awk -v l="$lineas_totales" -v t="$t_prom" \
        'BEGIN { if (t > 0) printf "%.2f", l / t; else printf "0.00" }')"
    speedup="$(awk -v base="$TIEMPO_BASE" -v t="$t_prom" \
        'BEGIN { if (t > 0) printf "%.2f", base / t; else printf "0.00" }')"

    printf "%-8d %12.6f %12.6f %12.6f %14.6f %15.2f %9.2fx\n" \
        "$n" "${tiempos[0]}" "${tiempos[1]}" "${tiempos[2]}" "$t_prom" "$lps" "$speedup"

    printf "%d,%.6f,%.6f,%.6f,%s,%s,%s,%s\n" \
        "$n" "${tiempos[0]}" "${tiempos[1]}" "${tiempos[2]}" "$t_prom" "$lineas_totales" "$lps" "$speedup" \
        >> "$CSV_HILOS"
done

echo ""
echo "Guardado en: $CSV_HILOS"
