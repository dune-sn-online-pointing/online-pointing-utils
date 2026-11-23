# generate old files

time ./scripts/sequence.sh -j json/old_es_bg.json --all -f -v >& oldesall.log &

time ./scripts/sequence.sh -j json/old_cc_bg.json --all -f -v>& oldccall.log &

#time ./scripts/sequence.sh -j json/old_central.json -bt -f -v >& oldcentral.log &