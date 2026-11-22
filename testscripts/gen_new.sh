# generate new files

time ./scripts/newsequence.sh -j json/new_es_bg.json -ct -f >& newes.log &

#time ./scripts/newsequence.sh -j json/new_cc_bg.json -ct -f >& newcc.log &

time ./scripts/newsequence.sh -j json/new_central_bg.json -ct -f >& newcentral.log &