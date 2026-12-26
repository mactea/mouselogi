"""云写字板的数据、保存和腾讯云 COS 同步。文件格式与 Windows、鸿蒙版一致。"""
import copy
import hashlib
import hmac
import os
import re
import time
import urllib.error
import urllib.request
import uuid

from . import config

LIMIT = config.LIMIT
INDEXES, BODIES = "mouselogi/notes/manifests/", "mouselogi/notes/documents/"
ID = re.compile(r"[0-9a-f]{32}")


class NotesError(Exception):
    pass


def require(condition, message="写字板数据格式错误"):
    if not condition:
        raise NotesError(message)


def units(text):
    """Windows 按 UTF-16 计算标题长度，三端保持一致。"""
    return len(text.encode("utf-16-le", "surrogatepass")) // 2


def decode(data):
    require(len(data) <= LIMIT, "单篇笔记超过 1 MiB")
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError:
        raise NotesError("需要有效的 UTF-8 文本") from None
    require("\0" not in text, "需要有效的 UTF-8 文本")
    return text


def new_id():
    return uuid.uuid4().hex


def valid_title(title):
    return bool(title.strip(" \t\r\n")) and not re.search(r"[\r\n\t]", title) and units(title) <= 128


class Note:
    def __init__(self, version="", clock=None, title="", text=""):
        # 标题为空表示已删除，仍要保留记录以便通知离线设备。
        self.version, self.clock, self.title, self.text = version, clock or {}, title, text


def edit(note, device, title, text):
    require(not title or valid_title(title), "请输入 1 到 128 个字符的名称")
    try:
        size = len(text.encode("utf-8"))
    except UnicodeEncodeError:
        raise NotesError("文本包含无效字符") from None
    require(size <= LIMIT, "单篇笔记超过 1 MiB，请拆分后保存")
    require("\0" not in text, "文本包含无效字符")
    note.version, note.title, note.text = new_id(), title, text
    note.clock = dict(note.clock, **{device: note.clock.get(device, 0) + 1})


def manifest(book):
    rows = ["MouseLogi/1\n"]
    for identity, note in sorted(book.items()):
        clock = "".join("%s:%d," % item for item in sorted(note.clock.items()))
        rows.append("\t".join((identity, note.version, clock, note.title)) + "\n")
    text = "".join(rows)
    require(len(text.encode()) <= LIMIT, "同步索引过大")
    return text


def parse(text):
    lines = text.split("\n")
    require(len(lines) >= 2 and lines[0] == "MouseLogi/1" and not lines[-1])
    book = {}
    for line in lines[1:-1]:
        fields = line.split("\t")
        require(len(fields) == 4 and ID.fullmatch(fields[0]) and ID.fullmatch(fields[1]) and fields[0] not in book)
        require(not fields[3] or valid_title(fields[3]))
        clock = {}
        entries = fields[2].split(",")
        require(len(entries) > 1 and not entries[-1])
        for entry in entries[:-1]:
            match = re.fullmatch(r"([0-9a-f]{32}):([0-9]{1,20})", entry)
            require(match and match[1] not in clock and 0 < int(match[2]) < 2 ** 64 - 1)
            clock[match[1]] = int(match[2])
        book[fields[0]] = Note(fields[1], clock, fields[3])
    return book


def covers(a, b):
    return all(a.get(device, 0) >= count for device, count in b.items())


def merge(book, remote):
    """按修改来源合并，不依赖各台电脑的时间。同时修改时两份都保留。"""
    for identity, source in sorted(remote.items()):
        incoming = copy.copy(source)
        current = book.get(identity)
        if current is None:
            book[identity] = incoming
            continue
        if covers(current.clock, incoming.clock):
            continue
        if covers(incoming.clock, current.clock):
            book[identity] = incoming
            continue
        take = (not incoming.title if bool(incoming.title) != bool(current.title)
                else incoming.version > current.version)
        winner, other = (incoming, copy.copy(current)) if take else (copy.copy(current), incoming)
        winner.clock = {device: max(winner.clock.get(device, 0), other.clock.get(device, 0))
                        for device in winner.clock.keys() | other.clock.keys()}
        book[identity] = winner
        if other.title and other.version not in book and other.version not in remote:
            title = other.title + "（冲突副本）"
            other.title = title if units(title) <= 128 else "冲突副本 " + other.version[:8]
            book[other.version] = other


def read_file(path):
    try:
        with open(path, "rb") as source:
            return decode(source.read(LIMIT + 1))
    except FileNotFoundError:
        return None
    except OSError as error:
        raise NotesError("文件读取失败：" + str(error.strerror)) from None


def write_file(path, text):
    try:
        old = config.read(path)
        if old != text:
            config.save(path, old, text)
    except (OSError, config.ConfigError) as error:
        raise NotesError("保存失败，请检查磁盘空间和文件权限（%s）" % error) from None


class Store:
    def __init__(self, root):
        self.root, self.book, self.history = root, {}, []
        os.makedirs(root, mode=0o700, exist_ok=True)
        self.device = read_file(root + "/device")
        if not self.device:
            self.device = new_id()
            write_file(root + "/device", self.device)
        require(ID.fullmatch(self.device))
        text = read_file(root + "/index")
        if text is None:
            return
        head, found, tail = text.partition("\nHistory/1\n")
        self.book = parse(head + "\n" if found else head)
        for row in filter(None, tail.split("\n")):
            fields = row.split("\t")
            require(len(fields) == 4 and ID.fullmatch(fields[0]) and ID.fullmatch(fields[1])
                    and fields[2].isdigit() and valid_title(fields[3]))
            self.history.append((fields[0], fields[1], int(fields[2]), fields[3]))
        for note in self.book.values():
            if note.title:
                note.text = read_file(self.body(note.version))
                require(note.text is not None, "笔记正文文件缺失：" + note.version)

    def body(self, version):
        return os.path.join(self.root, version + ".txt")

    def commit(self, book, now=None):
        """先写正文，最后写索引。中途断电时仍能打开上一次的内容。"""
        now, history, obsolete = int(now or time.time()), list(self.history), set()
        for identity, note in book.items():
            old = self.book.get(identity)
            if old and old.version == note.version:
                continue
            if note.title:
                write_file(self.body(note.version), note.text)
            if not old or not old.title:
                continue
            last = next((item for item in history if item[0] == identity), None)
            if not note.title or not last or now - last[2] >= 60:
                history.insert(0, (identity, old.version, now, old.title))
            else:
                obsolete.add(old.version)
        obsolete |= {item[1] for item in history[50:]}
        del history[50:]
        rows = "".join("%s\t%s\t%d\t%s\n" % item for item in history)
        write_file(self.root + "/index", manifest(book) + "History/1\n" + rows)
        self.book, self.history = book, history
        for version in obsolete - {item[1] for item in history} - {note.version for note in book.values()}:
            try:
                os.unlink(self.body(version))
            except OSError:
                pass

    def update(self, identity, title, text):
        book = dict(self.book)
        note = copy.copy(book.get(identity) or Note())
        edit(note, self.device, title, text)
        book[identity] = note
        self.commit(book)


class Settings:
    FIELDS = ("enabled", "accelerate", "bucket", "region", "access", "secret")

    def __init__(self, enabled=False, accelerate=False, bucket="", region="", access="", secret=""):
        self.enabled, self.accelerate, self.bucket = enabled, accelerate, bucket
        self.region, self.access, self.secret = region, access, secret

    def validate(self):
        require(len(self.bucket) <= 63 and re.fullmatch(r"[a-z0-9-]+-[0-9]+", self.bucket),
                "存储桶应包含 APPID，如 notes-1250000000")
        require(re.fullmatch(r"[a-z0-9-]{1,63}", self.region), "地域格式应为 ap-guangzhou 等")
        require(re.fullmatch(r"[A-Za-z0-9]+", self.access) and re.fullmatch(r"[!-~]+", self.secret),
                "请检查 SecretId 和 SecretKey")

    def host(self):
        return "%s.cos.%s.myqcloud.com" % (self.bucket, "accelerate" if self.accelerate else self.region)


def authorization(settings, method, path, query, parameters, now):
    def sign(key, text):
        return hmac.new(key.encode(), text.encode(), hashlib.sha1).hexdigest()
    period = "%d;%d" % (now - 60, now + 600)
    request = "%s\n%s\n%s\nhost=%s\n" % (method, path, query, settings.host())
    text = "sha1\n%s\n%s\n" % (period, hashlib.sha1(request.encode()).hexdigest())
    return ("q-sign-algorithm=sha1&q-ak=%s&q-sign-time=%s&q-key-time=%s&q-header-list=host&q-url-param-list=%s"
            "&q-signature=%s" % (settings.access, period, period, parameters, sign(sign(settings.secret, period), text)))


def element(xml, name):
    match = re.search("<%s>(.*?)</%s>" % (name, name), xml, re.S)
    require(match, "COS 列表缺少字段")
    return match[1]


def page(xml, tags):
    for row in re.findall(r"<Contents>(.*?)</Contents>", xml, re.S):
        key = element(row, "Key")
        if re.fullmatch(re.escape(INDEXES) + r"[0-9a-f]{32}\.tsv", key):
            tags[key] = element(row, "ETag")
    if element(xml, "IsTruncated") == "false":
        return ""
    marker = element(xml, "NextMarker")
    require(re.fullmatch(r"[a-z0-9/.-]+", marker), "COS 返回了无效分页")
    return marker


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *_):
        return None


class Cos:
    def __init__(self, settings):
        settings.validate()
        self.settings = copy.copy(settings)
        self.opener = urllib.request.build_opener(NoRedirect)

    def request(self, method, path, body=None, query="", parameters=""):
        address = "https://" + self.settings.host() + path + ("?" + query if query else "")
        request = urllib.request.Request(address, data=body, method=method.upper(), headers={
            "Authorization": authorization(self.settings, method, path, query, parameters, int(time.time())),
            "User-Agent": "MouseLogiNotes/1", "Content-Type": "application/octet-stream"})
        try:
            with self.opener.open(request, timeout=10) as response:
                data = response.read(LIMIT + 1)
                require(response.status == 200, "COS 请求失败，HTTP %d" % response.status)
                return decode(data)
        except urllib.error.HTTPError as error:
            with error:
                text = error.read(65536).decode("utf-8", "replace")
            if error.code == 403:
                raise NotesError("COS 403，请检查权限、密钥和系统时间") from None
            if (self.settings.accelerate and error.code == 400
                    and "<Code>BucketAccelerateNotEnabled</Code>" in text):
                self.settings.accelerate = False
                return self.request(method, path, body, query, parameters)
            raise NotesError("COS 请求失败，HTTP %d" % error.code) from None
        except (OSError, ValueError) as error:
            raise NotesError("无法连接 COS，请检查网络和地域") from error

    def list(self):
        tags, marker = {}, ""
        while True:
            query, parameters = "prefix=" + INDEXES.replace("/", "%2F"), "prefix"
            if marker:
                query, parameters = "marker=%s&%s" % (marker.replace("/", "%2F"), query), "marker;prefix"
            following = page(self.request("get", "/", None, query, parameters), tags)
            if not following:
                return tags
            require(following > marker, "COS 返回了无效分页")
            marker = following

    def get(self, key):
        return self.request("get", "/" + key)

    def put(self, key, text):
        self.request("put", "/" + key, text.encode())


class Sync:
    def __init__(self):
        self.tags, self.manifests = {}, {}

    def run(self, cloud, device, snapshot):
        """返回合并后的笔记。正文全部上传后才发布索引，别的设备不会读到半成品。"""
        tags, own = cloud.list(), INDEXES + device + ".tsv"
        published = set()
        local = {note.version: note.text for note in snapshot.values() if note.title}
        book = {identity: Note(note.version, dict(note.clock), note.title) for identity, note in snapshot.items()}
        for key, tag in sorted(tags.items()):
            if self.tags.get(key) != tag:
                self.manifests[key] = parse(cloud.get(key))
                self.tags[key] = tag
            published |= {note.version for note in self.manifests[key].values()}
            merge(book, self.manifests[key])
        for _, note in sorted(book.items()):
            if not note.title:
                continue
            key = BODIES + note.version + ".txt"
            if note.version in local:
                note.text = local[note.version]
            else:
                require(note.version in published, "找不到笔记正文")
                note.text = cloud.get(key)
            if note.version not in published:
                cloud.put(key, note.text)
        text = manifest(book)
        if book and (own not in tags or manifest(self.manifests[own]) != text):
            cloud.put(own, text)
            self.tags.pop(own, None)
        return book
