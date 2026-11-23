# generate new files

time ./scripts/newsequence.sh -j json/new_es_bg.json --allct -f >& newesall.log &

time ./scripts/newsequence.sh -j json/new_cc_bg.json --allct -f >& newccall.log &

#time ./scripts/newsequence.sh -j json/new_central_bg.json -ct -f >& newcentral.log &