#!/usr/bin/env bash
# format_parity.sh — PARIDAD entre formatos: LA VERDAD DE CAMPO de m9 (hito fm4).
#
# Mide el MISMO DSP de referencia (tests/refdsp/refcomp_dsp.h) envuelto en CLAP, VST3,
# VST2 (y LV2 cuando caiga en fm6) y exige que las lecturas del Chirimbolo coincidan.
# Los numeros esperados estan en tests/golden.json.
#
#   ./tests/format_parity.sh          ->  PARIDAD OK 42/42   (exit 0)
#
# Que prueba cada familia de checks:
#  - "RESULTADO OK"          : el ciclo de vida del formato funciona de punta a punta
#  - EQ plana / THD          : los buffers y el sr llegan bien (nada filtra, nada escala)
#  - ataque/release leidos   : los KNOBS viajan host->plugin por el camino correcto
#                              (normalizado en VST2/VST3, unidades naturales en CLAP)
#  - knobs 40/200 y makeup   : no es casualidad del valor por defecto: otro knob, otra lectura
set -uo pipefail
cd "$(dirname "$0")/.."

CLI=build/chirimbolo-cli
GOLD=tests/golden.json
TIMEOUT=${TIMEOUT:-120}

command -v jq >/dev/null || { echo "Falta jq (sudo pacman -S jq)" >&2; exit 2; }
[ -x "$CLI" ] || { echo "Falta $CLI: ejecuta ./build.sh" >&2; exit 2; }
[ -f "$GOLD" ] || { echo "Falta $GOLD" >&2; exit 2; }

# sujetos: si faltan, se construyen solos (el mismo build.sh de siempre)
if [ ! -e tests/refdsp/build/refcomp.clap ] || [ ! -e tests/refdsp/build/refcomp.vst3 ] \
   || [ ! -e tests/refdsp/build/refcomp.vst.so ]; then
  echo "Construyendo los sujetos de paridad (tests/refdsp/build.sh)…"
  ./tests/refdsp/build.sh >/dev/null 2>&1 || { echo "FALLO al construir los sujetos" >&2; exit 2; }
fi

# knob <nombre> <valor-natural> <unidades-del-formato>  ->  "--param <indice>=<valor>"
# VST2/VST3 hablan en normalizado 0..1: se convierte con los mismos min/max de refcomp_dsp.h.
knobArg() {
  local n="$1" v="$2" uni="$3" i mn mx
  i=$(jq -r --arg n "$n" '.knobs[$n].i // empty' "$GOLD")
  [ -n "$i" ] || return 0
  if [ "$uni" = "normalizado" ]; then
    mn=$(jq -r --arg n "$n" '.knobs[$n].min' "$GOLD")
    mx=$(jq -r --arg n "$n" '.knobs[$n].max' "$GOLD")
    v=$(awk -v v="$v" -v a="$mn" -v b="$mx" 'BEGIN{printf "%.6f", (v-a)/(b-a)}')
  fi
  printf -- '--param %s=%s' "$i" "$v"
}

pass=0; fail=0; skipfmt=0
for f in $(jq -r '.formatos[].id' "$GOLD"); do
  ruta=$(jq -r --arg f "$f" '.formatos[] | select(.id==$f) | .ruta' "$GOLD")
  uni=$(jq -r --arg f "$f" '.formatos[] | select(.id==$f) | .unidades' "$GOLD")
  opt=$(jq -r --arg f "$f" '.formatos[] | select(.id==$f) | .opcional // false' "$GOLD")
  if [ ! -e "$ruta" ]; then
    if [ "$opt" = "true" ]; then echo "-- $f: SKIP (no existe $ruta: backend pendiente)"; skipfmt=$((skipfmt+1));
    else echo "-- $f: FALTA EL SUJETO $ruta"; fail=$((fail+1)); fi
    continue
  fi
  echo "== $f  ($ruta, knobs en $uni)"
  nruns=$(jq '.runs | length' "$GOLD")
  for ((ri=0; ri<nruns; ri++)); do
    rid=$(jq -r ".runs[$ri].id" "$GOLD")
    modo=$(jq -r ".runs[$ri].modo" "$GOLD")
    envs=$(jq -r ".runs[$ri].env // empty" "$GOLD")
    args=""
    while IFS=$'\t' read -r kname kval; do
      [ -n "$kname" ] || continue
      a=$(knobArg "$kname" "$kval" "$uni"); [ -n "$a" ] && args="$args $a"
    done < <(jq -r ".runs[$ri].knobs // {} | to_entries[] | \"\(.key)\t\(.value)\"" "$GOLD")

    out=$(env $envs CHIRIMBOLO_MEASURE="$modo" timeout "$TIMEOUT" "$CLI" "$ruta" $args 2>&1)
    rc=$?

    nchecks=$(jq ".runs[$ri].checks | length" "$GOLD")
    for ((ci=0; ci<nchecks; ci++)); do
      nombre=$(jq -r ".runs[$ri].checks[$ci].nombre" "$GOLD")
      espera=$(jq -r ".runs[$ri].checks[$ci].espera" "$GOLD")
      tol=$(jq -r ".runs[$ri].checks[$ci].tol" "$GOLD")
      extrae=$(jq -r ".runs[$ri].checks[$ci].extrae // \"sed\"" "$GOLD")
      pat=$(jq -r ".runs[$ri].checks[$ci].grep" "$GOLD")
      sedre=$(jq -r ".runs[$ri].checks[$ci].sed // empty" "$GOLD")

      if [ "$extrae" = "conta" ]; then
        got=$(printf '%s\n' "$out" | grep -c -- "$pat")
      else
        got=$(printf '%s\n' "$out" | grep -E -- "$pat" | head -1 | sed -E -e "$sedre")
      fi

      ok=0
      if [ -n "$got" ] && [ "$got" != "$pat" ]; then
        ok=$(awk -v g="$got" -v e="$espera" -v t="$tol" \
             'BEGIN{d=g-e; if(d<0)d=-d; print (d<=t+0.000000001) ? 1 : 0}')
      fi
      if [ "$ok" = "1" ]; then
        pass=$((pass+1)); printf '   \xE2\x9C\x93 %-8s %-52s %s\n' "$rid" "$nombre" "$got"
      else
        fail=$((fail+1))
        printf '   \xE2\x9C\x97 %-8s %-52s got=[%s] esperado=%s +-%s (rc=%s)\n' \
               "$rid" "$nombre" "$got" "$espera" "$tol" "$rc"
        printf '%s\n' "$out" | tail -4 | sed 's/^/       | /'
      fi
    done
  done
done

total=$((pass+fail))
echo
if [ "$fail" -eq 0 ]; then
  echo "PARIDAD OK $pass/$total  (formatos medidos: $(jq -r '[.formatos[] | select(.opcional!=true)] | length' "$GOLD"))"
  [ "$skipfmt" -gt 0 ] && echo "  (pendientes: $skipfmt formato(s) sin sujeto/backend)"
  exit 0
else
  echo "PARIDAD FALLO $fail/$total"
  exit 1
fi
