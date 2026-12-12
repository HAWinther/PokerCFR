#!/bin/bash

./build-taiwanese/cfr_taiwanese_disk train 9486571 \
  strategies/taiwanese-natural-disk.sqlite3 \
  --resume --batch-size 1 --memory-mib 1024 \
  --checkpoint-every 10000

./build-taiwanese/cfr_taiwanese_disk response \
  strategies/taiwanese-natural-disk.sqlite3 \
  100 100 200 --memory-mib 64 --eval-seed 123 \
  --csv /tmp/taiwanese-20m-average.csv

./build-taiwanese/cfr_taiwanese_disk response \
  strategies/taiwanese-natural-disk.sqlite3 \
  100 100 200 --memory-mib 64 --eval-seed 123 \
  --policy updated-average \
  --csv /tmp/taiwanese-20m-updated.csv
