#!/bin/bash
set -euo pipefail
umask 077
dir=build/ssh
mkdir -p "$dir/keys"
chmod 700 "$dir/keys"
cd "$dir/keys"
if [ ! -f host.pem ]; then openssl genpkey -algorithm ED25519 -out host.pem; fi
openssl pkey -in host.pem -outform DER -out HOST.KEY
openssl pkey -in host.pem -pubout -outform DER -out host.pub
if [ ! -f admin ]; then ssh-keygen -q -t ed25519 -N '' -f admin; fi
ssh-keygen -y -f admin | cut -d' ' -f2 | base64 -d >ADMIN.PUB
python3 - <<'PY'
import pathlib,base64
p=pathlib.Path
pub=p('host.pub').read_bytes()
assert pub[:12]==bytes.fromhex('302a300506032b6570032100') and len(pub)==44
key=p('ADMIN.PUB').read_bytes()
assert len(key)==51
p('known_hosts').write_text('[127.0.0.1]:2222 ssh-ed25519 '+base64.b64encode(key[:19]+pub[12:]).decode()+'\n')
PY
cd ../../..
echo '10.0.2.15 255.255.255.0 10.0.2.2 FTP+SSH' > "$dir/NET.CFG"
cp build/connection/system.img "$dir/system.tmp"
disk="$dir/system.tmp@@$(( $1 * 512 ))"
mmd -i "$disk" ::/SSH
mcopy -o -i "$disk" "$dir"/keys/{HOST.KEY,ADMIN.PUB} ::/SSH/
mcopy -o -i "$disk" bin/resman-ssh.bin ::/RESMAN.BIN
mcopy -o -i "$disk" bin/ssh.exe ::/NETWORK.EXE
mcopy -o -i "$disk" bin/rccp.exe ::/RCCP.EXE
mcopy -o -i "$disk" "$dir/NET.CFG" ::/NET.CFG
mv "$dir/system.tmp" "$dir/system.img"
