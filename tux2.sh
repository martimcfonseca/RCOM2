sudo ifconfig if_e1 172.16.51.1/24
sudo sysctl -w net.ipv4.icmp_echo_ignore_broadcasts=0
sudo route add -net 172.16.50.0/24 gw 172.16.51.253

sudo route add -net 172.16.1.0/24 gw 172.16.51.254

sysctl net.ipv4.conf.if_e1.accept_redirects=0
sysctl net.ipv4.conf.all.accept_redirects=0