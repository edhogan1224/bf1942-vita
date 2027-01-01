# Sourced inside WSL. SDK is read-only; everything written goes under the project on D:.
export P=/mnt/d/BF1942-Vita VITASDK=/opt/vitasdk PYTHONDONTWRITEBYTECODE=1
export PATH=$VITASDK/bin:$PATH TMPDIR=$P/out/temp TMP=$P/out/temp TEMP=$P/out/temp
export OV=$P/sdk-overlay LOG=$P/out/sessions
