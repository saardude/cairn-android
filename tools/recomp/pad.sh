# Runs on the Thor: press the built-in controller. pad.sh <a|b|x|y|l1|r1|l2|r2|start|select|up|down|left|right|ls:<x>,<y>|rs:<x>,<y>> [seconds held]
D=$(getevent -pl 2>/dev/null | grep -B1 'Odin Controller' | grep -o '/dev/input/event[0-9]*')
h=${2:-0.12}; ev() { sendevent $D $1 $2 $3; }; go() { sendevent $D 0 0 0; }
case $1 in a) k=304;; b) k=305;; x) k=307;; y) k=308;; l1) k=310;; r1) k=311;; l2) k=312;; r2) k=313;; select) k=314;; start) k=315;; up) k=544;; down) k=545;; left) k=546;; right) k=547;;
ls:*|rs:*) v=${1#*:}; case $1 in ls*) p=0; q=1;; *) p=2; q=5;; esac; ev 3 $p ${v%,*}; ev 3 $q ${v#*,}; go; sleep $h; ev 3 $p 0; ev 3 $q 0; go; exit;; *) echo "unknown button $1"; exit 1;; esac
ev 1 $k 1; go; sleep $h; ev 1 $k 0; go
