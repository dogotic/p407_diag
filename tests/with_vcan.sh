#!/bin/sh
# Pokreni naredbu u izoliranom mrežnom prostoru s vlastitim vcan0 i vcan1; bez
# sudo-a i bez dodira s pravim can0. 77 = preskočeno (nema vcan-a ili user namespacea).
exec unshare -Urn sh -c '
  for i in vcan0 vcan1; do ip link add dev $i type vcan 2>/dev/null && ip link set $i up || exit 77; done
  exec "$@"' sh "$@"
