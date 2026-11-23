# generate old files

time ./scripts/sequence.sh -j json/old_es_bg.json -bt -f -v >& oldes.log &

time ./scripts/sequence.sh -j json/old_cc_bg.json -bt -f -v>& oldcc.log &

#time ./scripts/sequence.sh -j json/old_central.json -bt -f -v >& oldcentral.log &