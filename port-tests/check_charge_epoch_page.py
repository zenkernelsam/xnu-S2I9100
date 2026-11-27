#!/usr/bin/env python3
"""Exercise the actual host PageMap read against the observed split epoch."""
from datetime import datetime
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import struct
import sys

if os.environ.get('I9100_CPU_CAPPED') != '1':
    os.execvpe('taskset', ['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',
        sys.executable,'-B',__file__], dict(os.environ,I9100_CPU_CAPPED='1'))
repo=Path(__file__).resolve().parents[1]
scripts=repo.parent/'uniloader-S2I9100/scripts/i9100'


def module(name,path):
    spec=importlib.util.spec_from_file_location(name,path)
    value=importlib.util.module_from_spec(spec);spec.loader.exec_module(value)
    return value


memory=module('charge_page_memory',scripts/'live-memory.py')
handoff=module('charge_page_handoff',scripts/'charge-handoff.py')
out=repo/'out'/('charge-epoch-page-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f'))
out.mkdir()


def epoch(sequence,temperature):
    words=[0x45433949,2,128,3,14,1,1,1,1,0,0,0,0,0,1,1,
           37,3803,temperature,0,0,0,75,0,74,0,74,133541,0,0,sequence,0]
    raw=struct.pack('<32I',*words)
    raw=raw[:124]+struct.pack('<I',handoff.checksum(raw))
    handoff.decode_epoch(raw,0)
    return raw


old=epoch(307,351);new=epoch(308,352)
(out/'old-epoch.bin').write_bytes(old);(out/'new-epoch.bin').write_bytes(new)


def read_with_publish_between_requests(offset):
    live=bytearray(0x4000);live[offset:offset+128]=old
    l1=bytearray(0x4000);struct.pack_into('<I',l1,(0x80000000>>20)*4,0x40000002)
    calls=[]
    def physical(address,count):
        if address==0x41000000 and count==0x4000:
            return bytes(l1)
        memory.ram(address,count)
        at=address-0x40000000
        assert 0<=at and at+count<=len(live)
        raw=bytes(live[at:at+count]);calls.append(dict(address=hex(address),bytes=count))
        # A complete atomic publication happens after the first immutable
        # response. No byte-by-byte writer race is needed for this failure.
        if len(calls)==1:live[offset:offset+128]=new
        return raw
    pmap=memory.PageMap(physical,0x41000000)
    return pmap.read(0x80000000+offset,128),calls


split,calls=read_with_publish_between_requests(4012)
assert [item['bytes'] for item in calls]==[84,44]
assert split==old[:84]+new[84:]
assert handoff.checksum(split)!=struct.unpack_from('<I',split,124)[0]
try:
    handoff.decode_epoch(split,0)
except ValueError:
    pass
else:
    raise AssertionError('Actual decoder accepted the torn split epoch')
(out/'split-epoch.bin').write_bytes(split)
aligned,aligned_calls=read_with_publish_between_requests(4096)
assert [item['bytes'] for item in aligned_calls]==[128]
assert aligned==old and handoff.decode_epoch(aligned,0)['sequence']==307
# Every 128-aligned address has room for one whole epoch in its 4KiB page.
assert all(offset+128<=4096 for offset in range(0,4096,128))
source_hashes={str(path):hashlib.sha256(path.read_bytes()).hexdigest()
               for path in (scripts/'live-memory.py',scripts/'charge-handoff.py')}
result=dict(result='PASS',hardware=False,actual_reader_source=source_hashes,
    split_page=dict(offset=4012,calls=calls,crc_valid=False),
    aligned_page=dict(offset=0,calls=aligned_calls,crc_valid=True),
    limit='Actual host PageMap/decoder with atomic publications between requests. ARM symbol alignment and live CRC still require separate checks.')
(out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
print('PASS actual PageMap: 84+44 split observes two epochs; aligned single 128-byte response stays CRC-valid',flush=True)
print('EVIDENCE',out,flush=True)
