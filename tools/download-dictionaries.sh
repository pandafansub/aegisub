#!/bin/sh
# Usage: download-dictionaries.sh FOLDER
set -e

commit=79195b017e6d70151337856c59e7d13d311d6630
dest="$1"
mkdir -p "$dest"

for file in \
  en/en_US.aff en/en_US.dic en/README_en_US.txt \
  pt_BR/pt_BR.aff pt_BR/pt_BR.dic pt_BR/README_pt_BR.txt \
  pt_PT/pt_PT.aff pt_PT/pt_PT.dic pt_PT/LICENSES.txt:LICENSES_pt_PT.txt \
  es/es_ES.aff es/es_ES.dic es/LICENSE.md:LICENSE_es_ES.md
do
  src="${file%%:*}"
  name="${file#*:}"
  [ "$name" = "$file" ] && name="$(basename "$src")"
  [ -f "$dest/$name" ] || curl -fsSL "https://raw.githubusercontent.com/LibreOffice/dictionaries/$commit/$src" -o "$dest/$name"
done
