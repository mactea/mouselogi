import hashlib
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from mouselogi import notes as n


class Cloud:
    def __init__(self):
        self.objects, self.reads, self.writes, self.broken = {}, 0, 0, False

    def list(self):
        return {k: hashlib.sha1(v.encode()).hexdigest() for k, v in self.objects.items() if k.startswith(n.INDEXES)}

    def get(self, key):
        self.reads += 1
        return self.objects[key]

    def put(self, key, text):
        if self.broken and key.startswith(n.INDEXES):
            raise n.NotesError("网络中断")
        self.writes += 1
        self.objects[key] = text


class NotesTest(unittest.TestCase):
    def test_same_signature_as_windows(self):
        settings = n.Settings(True, False, "notes-123456", "ap-guangzhou", "test", "test-secret")
        settings.validate()
        text = n.authorization(settings, "get", "/", "prefix=mouselogi%2Fnotes%2Fmanifests%2F", "prefix", 1700000000)
        self.assertTrue(text.endswith("q-signature=f9ad677b00e177d7f0b831a66be42c4877733fa2"))

    def test_same_manifest_as_windows(self):
        a = "a" * 32
        text = "MouseLogi/1\n%s\t%s\t%s:1,\t脚本\n" % ("0" * 32, "1" * 32, a)
        self.assertEqual(n.manifest(n.parse(text)), text)
        for bad in (text.replace(":1,", ":0,"), text.replace("0" * 32, "../"), text + "x"):
            with self.assertRaises(n.NotesError):
                n.parse(bad)

    def test_pages(self):
        key, tags = n.INDEXES + "a" * 32 + ".tsv", {}
        row = "<Contents><Key>%s</Key><ETag>v1</ETag></Contents>" % key
        self.assertEqual(n.page(row + "<IsTruncated>true</IsTruncated><NextMarker>%s</NextMarker>" % key, tags), key)
        self.assertEqual(tags, {key: "v1"})
        self.assertEqual(n.page("<IsTruncated>false</IsTruncated>", tags), "")

    def test_sync_and_conflicts(self):
        for left_wins in (False, True):
            cloud, a, b = Cloud(), n.Sync(), n.Sync()
            one, two, identity = n.new_id(), n.new_id(), n.new_id()
            left = {identity: n.Note()}
            n.edit(left[identity], one, "标题", "内容\r\n🌏")
            cloud.broken = True
            with self.assertRaises(n.NotesError):
                a.run(cloud, one, left)
            self.assertEqual(cloud.list(), {})
            cloud.broken = False
            left = a.run(cloud, one, left)
            right = b.run(cloud, two, {})
            self.assertEqual(right[identity].text, "内容\r\n🌏")
            right = b.run(cloud, two, right)
            cloud.reads = cloud.writes = 0
            right = b.run(cloud, two, right)
            self.assertEqual((cloud.reads, cloud.writes), (0, 0))

            n.edit(left[identity], one, "标题", "A")
            n.edit(right[identity], two, "标题", "B")
            left[identity].version, right[identity].version = ("f" * 32, "1" * 32)[::1 if left_wins else -1]
            left = a.run(cloud, one, left)
            right = b.run(cloud, two, right)
            left = a.run(cloud, one, left)
            self.assertEqual(n.manifest(left), n.manifest(right))
            self.assertEqual({note.text for note in left.values()}, {"A", "B"})

            n.edit(left[identity], one, "", "")
            n.edit(right[identity], two, "改名", "离线修改")
            left = a.run(cloud, one, left)
            right = b.run(cloud, two, right)
            left = a.run(cloud, one, left)
            self.assertEqual(n.manifest(left), n.manifest(right))
            self.assertEqual(left[identity].title, "")
            self.assertIn("离线修改", {note.text for note in n.Sync().run(cloud, n.new_id(), {}).values()})

    def test_local_history(self):
        with tempfile.TemporaryDirectory() as root:
            store, identity = n.Store(root), n.new_id()
            store.update(identity, "计划", "一")
            first = store.book[identity].version
            store.update(identity, "计划", "二")
            second = store.book[identity].version
            store.update(identity, "计划", "三")
            self.assertFalse(os.path.exists(store.body(second)))
            again = n.Store(root)
            self.assertEqual((again.device, again.book[identity].text), (store.device, "三"))
            self.assertEqual([h[1] for h in again.history], [first])
            again.update(identity, "", "")
            self.assertEqual(n.read_file(again.body(n.Store(root).history[0][1])), "三")
            self.assertEqual(os.stat(root + "/index").st_mode & 0o077, 0)


if __name__ == "__main__":
    unittest.main()
