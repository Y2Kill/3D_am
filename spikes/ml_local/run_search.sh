#!/usr/bin/env bash
# Test C: semantic search per embedding model, plain and enriched by VLM descriptions.
# env: LMS_EXE (lms CLI), S8_PYTHON (python with requirements.txt); args: embedding model keys.
set -u
cd "$(dirname "$0")" || exit 1
L="${LMS_EXE:-lms}"
PY="${S8_PYTHON:-python}"
ENRICH="${S8_ENRICH:-_out/vision_qwen_qwen3.5-4b.jsonl}"
export PYTHONIOENCODING=utf-8
[ $# -gt 0 ] || set -- text-embedding-nomic-embed-text-v2-moe text-embedding-qwen3-embedding-8b
for m in "$@"; do
  "$L" unload --all >/dev/null
  "$L" load "$m" -y >/dev/null 2>&1
  echo "=== $m vram=$(nvidia-smi --query-gpu=memory.used --format=csv,noheader)" | tee -a _out/search_log.txt
  "$PY" search.py "$m" | tee -a _out/search_log.txt
  "$PY" search.py "$m" "$ENRICH" | tail -1 | tee -a _out/search_log.txt
done
"$L" unload --all >/dev/null
