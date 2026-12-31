#!/usr/bin/env bash
set -euo pipefail
for i in 00 01 02 03 04 05 06; do cat tools/rr843_$i; done | base64 -d | gunzip > /tmp/lot843.patch
git apply --whitespace=nowarn /tmp/lot843.patch
rm -f tools/rr843_00 tools/rr843_01 tools/rr843_02 tools/rr843_03 tools/rr843_04 tools/rr843_05 tools/rr843_06 tools/fix843.sh .github/workflows/tmp843.yml
git -c user.name=Buffy -c user.email=noreply@freebuff.com add -A
git -c user.name=Buffy -c user.email=noreply@freebuff.com commit -q -m "Noyau 0.1.843 : le reseau sous WindClone, facon Linux" -m "Carte RTL8139 emulee derriere netnic (e1000 conserve), ARP/ICMP avec ping reel et temps de reponse, adresse configurable (ifconfig, ip addr, route), sockets UDP/TCP noyau avec recv/send bloquants et delai, client DHCP sur -net user, outils /bin ifconfig, ip, route, ping, dns, wget HTTP/1.0 vers fichier. Test QEMU tools/tests/net-linux-test.py (make test-net) sur rtl8139 et e1000." -m "COORDINATION #260" -m "Co-authored-by: Claude <noreply@anthropic.com>
Co-Authored-By: Freebuff <noreply@freebuff.com>"
git push origin HEAD:freebuff/noyau-0.1.842
