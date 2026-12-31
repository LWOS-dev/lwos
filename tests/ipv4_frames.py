"""Link-local frame checks on an anonymous socket pair attached only to QEMU."""
import socket
import struct

def checksum(data):
    data += bytes(len(data)%2)
    value = sum(word for word, in struct.iter_unpack('!H', data))
    while value >> 16:
        value = (value & 65535) + (value >> 16)
    return struct.pack('!H', 65535-value)

def frames(link, exact):
    mac = bytes.fromhex('525400123456')
    peer = bytes.fromhex('525400123457')
    guest = socket.inet_aton('10.0.2.15')
    host = socket.inet_aton('10.0.2.2')
    link.settimeout(3)

    def send(packet):
        packet = packet.ljust(60, bytes(1))
        link.sendall(struct.pack('!I', len(packet)) + packet)

    def receive():
        n, = struct.unpack('!I', exact(link, 4))
        return bytes(exact(link, n))

    # netif_set_up announces the local address.
    announce = receive()
    assert announce[12:14] == b'\x08\x06' and announce[28:32] == guest
    arp = struct.pack('!HHBB', 1, 0x800, 6, 4)
    send(b'\xff'*6+peer+b'\x08\x06'+arp+b'\x00\x01'+peer+host+bytes(6)+guest)
    assert receive()[:42] == peer+mac+b'\x08\x06'+arp+b'\x00\x02'+mac+guest+peer+host

    ping = b'\x08\0\0\0\x12\x34\x00\x01LWOS!'
    ping = ping[:2]+checksum(ping)+ping[4:]
    header = struct.pack('!BBHHHBBH', 0x45, 0, 20+len(ping), 17, 0, 64, 1, 0)+host+guest
    eth = mac+peer+b'\x08\x00'
    send(eth+header+ping)  # checksum is deliberately absent
    link.settimeout(.25)
    try: receive()
    except socket.timeout: pass
    else: raise AssertionError('bad IPv4 checksum accepted')
    link.settimeout(3)
    send(eth+header[:10]+checksum(header)+header[12:]+ping)
    reply = receive()
    assert reply[:14] == peer+mac+b'\x08\x00'
    assert reply[26:34] == guest+host and checksum(reply[14:34]) == bytes(2)
    icmp = reply[34:34+len(ping)]
    assert icmp[:2] == bytes(2) and icmp[4:] == ping[4:] and checksum(icmp)==bytes(2)
