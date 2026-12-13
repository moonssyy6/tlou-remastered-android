import json
from pathlib import Path
import struct
import tempfile
import unittest
from inspect_dump import inspect, read_sfo, language

def sfo(rows):
    keys=b""; vals=b""; entries=[]
    for k,v in rows.items():
        raw=v.encode()+b"\0"
        entries.append(struct.pack("<HHIII",len(keys),0x0204,len(raw),len(raw),len(vals)))
        keys+=k.encode()+b"\0"; vals+=raw
    ko=20+16*len(entries)
    return b"\0PSF"+struct.pack("<4I",0x101,ko,ko+len(keys),len(entries))+b"".join(entries)+keys+vals

class Test(unittest.TestCase):
    def test_inventory(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp); (p/"sce_sys").mkdir()
            (p/"sce_sys/param.sfo").write_bytes(sfo({"TITLE":"The Last of Us Part II","TITLE_ID":"CUSA07820","APP_VER":"01.00"}))
            (p/"eboot.bin").write_bytes(b"fake test data")
            (p/"french-sp.psarc").write_bytes(b"xyz")
            (p/"brazilian-sp.psarc").write_bytes(b"abc")
            out=inspect(p)
            self.assertEqual(out["candidate_bytes"],3)
            self.assertEqual(out["safe_to_delete"],[])
            self.assertEqual(out["playability"],"unverified")
            self.assertEqual(len(out["eboot_sha256"]),64)
            self.assertEqual((p/"french-sp.psarc").read_bytes(),b"xyz")
    def test_wrong_title(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp); (p/"sce_sys").mkdir()
            (p/"sce_sys/param.sfo").write_bytes(sfo({"TITLE":"The Last of Us Remastered","TITLE_ID":"CUSA00552"}))
            with self.assertRaises(ValueError): inspect(p)
    def test_bad_sfo(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/"param.sfo"; p.write_bytes(b"\0PSF"+b"\xff"*16)
            with self.assertRaises(ValueError): read_sfo(p)
    def test_language(self):
        self.assertEqual(language("brazilian-sp.psarc"),"brazilian")
        self.assertEqual(language("pt-br-sp.psarc"),"pt-br")
        self.assertIsNone(language("common.psarc"))

if __name__=="__main__": unittest.main()
