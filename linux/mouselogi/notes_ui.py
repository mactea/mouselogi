"""云写字板窗口。"""
import copy
import json
import os
import threading
import time

import gi

gi.require_version("Gtk", "4.0")
gi.require_version("Adw", "1")
from gi.repository import Adw, Gio, GLib, Gtk  # noqa: E402

from . import notes, paths  # noqa: E402


def keyring():
    gi.require_version("Secret", "1")
    from gi.repository import Secret
    schema = Secret.Schema.new("io.mouselogi.Notes", Secret.SchemaFlags.NONE,
                               {"kind": Secret.SchemaAttributeType.STRING})
    return Secret, schema


def load_settings():
    """COS 凭据只放在系统钥匙串中。没配置过时不会触碰钥匙串。"""
    if not os.path.exists(paths.NOTES + "/sync-configured"):
        return notes.Settings()
    try:
        secret, schema = keyring()
        text = secret.password_lookup_sync(schema, {"kind": "cos"}, None)
        settings = notes.Settings(**json.loads(text)) if text else notes.Settings()
        if settings.enabled:
            settings.validate()
        return settings
    except (GLib.Error, ValueError, TypeError, ImportError):
        raise notes.NotesError("无法读取同步设置，请重新配置") from None


def save_settings(settings):
    if settings.enabled:
        settings.validate()
    try:
        secret, schema = keyring()
        text = json.dumps({name: getattr(settings, name) for name in settings.FIELDS})
        saved = secret.password_store_sync(schema, {"kind": "cos"}, secret.COLLECTION_DEFAULT,
                                           "MouseLogi 云写字板", text, None)
    except (GLib.Error, ValueError, ImportError):
        saved = False
    notes.require(saved, "无法把凭据存入系统钥匙串")
    notes.write_file(paths.NOTES + "/sync-configured", "1")


class Window(Adw.ApplicationWindow):
    def __init__(self, app):
        super().__init__(application=app, title="云写字板", default_width=880, default_height=580)
        self.store = notes.Store(paths.NOTES)
        self.settings, self.sync = notes.Settings(), notes.Sync()
        self.active, self.dirty, self.loading, self.views, self.rows = "", False, False, {}, {}
        self.first_edit = self.last_edit = self.first_change = self.next_sync = 0
        self.failures, self.running, self.generation, self.region_until = 0, False, 0, 0

        header = Adw.HeaderBar()
        add = Gtk.Button(icon_name="list-add-symbolic", tooltip_text="新建 (Ctrl+N)", action_name="win.new")
        header.pack_start(add)
        menu = Gio.Menu()
        for section in ((("改名", "rename"), ("删除", "delete")),
                        (("查找和替换", "find"), ("恢复历史副本", "history")),
                        (("导入文本文件", "import"), ("导出为文本文件", "export")),
                        (("立即保存并同步", "save"), ("云同步设置", "settings"))):
            part = Gio.Menu()
            for label, name in section:
                part.append(label, "win." + name)
            menu.append_section(None, part)
        header.pack_end(Gtk.MenuButton(icon_name="open-menu-symbolic", menu_model=menu, tooltip_text="菜单"))
        self.list = Gtk.ListBox(css_classes=["navigation-sidebar"])
        self.list.connect("row-selected", self.on_row)
        side = Gtk.ScrolledWindow(child=self.list, width_request=210, hscrollbar_policy=Gtk.PolicyType.NEVER)
        self.stack, self.status = Gtk.Stack(hexpand=True, vexpand=True), Gtk.Label(
            xalign=0, margin_start=14, margin_end=14, margin_top=4, margin_bottom=6, css_classes=["dim-label", "caption"])
        self.find_text, self.replace_text = Gtk.Entry(placeholder_text="查找", hexpand=True), Gtk.Entry(
            placeholder_text="替换为", hexpand=True)
        bar = Gtk.Box(spacing=6, margin_start=8, margin_end=8, margin_top=6, margin_bottom=6)
        for child in (self.find_text, self.replace_text):
            bar.append(child)
        for label, action in (("下一个", self.find_next), ("替换", self.replace), ("全部替换", self.replace_all)):
            button = Gtk.Button(label=label)
            button.connect("clicked", lambda _, run=action: run())
            bar.append(button)
        self.find_text.connect("activate", lambda *_: self.find_next())
        self.finder = Gtk.Revealer(child=bar)
        right = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        for child in (self.finder, self.stack, self.status):
            right.append(child)
        panes = Gtk.Box()
        for child in (side, Gtk.Separator(), right):
            panes.append(child)
        view = Adw.ToolbarView(content=panes)
        view.add_top_bar(header)
        self.set_content(view)

        for name, keys, run in (
                ("new", ["<Ctrl>n"], self.on_new), ("rename", ["F2"], self.on_rename), ("delete", [], self.on_delete),
                ("find", ["<Ctrl>f", "<Ctrl>h"], self.on_find), ("history", [], self.on_history),
                ("import", ["<Ctrl>o"], self.on_import), ("export", ["<Ctrl><Shift>s"], self.on_export),
                ("save", ["<Ctrl>s"], self.on_save), ("settings", [], self.on_settings),
                ("next", ["<Ctrl>Tab"], lambda: self.move(1)), ("previous", ["<Ctrl><Shift>Tab"], lambda: self.move(-1))):
            action = Gio.SimpleAction.new(name, None)
            action.connect("activate", lambda *_, call=run: self.guard(call))
            self.add_action(action)
            app.set_accels_for_action("win." + name, keys)
        # 文本框自身会占用 Ctrl+Tab，因此在窗口捕获阶段处理。
        keys = Gtk.EventControllerKey(propagation_phase=Gtk.PropagationPhase.CAPTURE)
        keys.connect("key-pressed", self.on_key)
        self.add_controller(keys)
        self.connect("close-request", self.on_close)
        self.connect("notify::is-active", self.on_focus)
        try:
            self.settings = load_settings()
            self.say("已保存到本机 · 等待同步" if self.settings.enabled else "仅保存在这台电脑")
        except notes.NotesError as error:
            self.say("仅保存在这台电脑 · %s" % error)
        self.refresh(notes.read_file(paths.NOTES + "/selected") or "")
        GLib.timeout_add(100, self.tick)

    def say(self, text):
        self.status.set_text(text)

    def guard(self, run, *arguments):
        try:
            return run(*arguments)
        except (notes.NotesError, OSError) as error:
            self.alert(str(error))

    def alert(self, text):
        dialog = Adw.AlertDialog(heading="云写字板", body=text)
        dialog.add_response("ok", "知道了")
        dialog.present(self)

    # ---- 列表与编辑 ----
    def order(self):
        return [identity for identity, note in self.store.book.items() if note.title] or [""]

    def title(self, identity):
        return self.store.book[identity].title if identity else "新笔记"

    def refresh(self, preferred):
        """按已保存的内容重建左侧列表，保留每篇笔记的编辑框和撤销记录。"""
        self.loading = True
        self.list.remove_all()
        self.rows = {}
        for identity in self.order():
            row = Gtk.ListBoxRow(child=Gtk.Label(label=self.title(identity), xalign=0, ellipsize=3))
            row.identity = identity
            self.rows[identity] = row
            self.list.append(row)
        for identity in set(self.views) - set(self.rows):
            self.stack.remove(self.views.pop(identity).get_parent())
        self.loading = False
        self.select(preferred if preferred in self.rows else next(iter(self.rows)))

    def select(self, identity):
        self.active = identity
        if identity not in self.views:
            view = Gtk.TextView(wrap_mode=Gtk.WrapMode.WORD_CHAR, left_margin=16, right_margin=16, top_margin=12,
                                bottom_margin=12, pixels_below_lines=3)
            view.get_buffer().set_enable_undo(False)
            view.get_buffer().set_text(self.store.book[identity].text if identity else "")
            view.get_buffer().set_enable_undo(True)
            view.get_buffer().connect("changed", self.on_change)
            self.views[identity] = view
            self.stack.add_child(Gtk.ScrolledWindow(child=view))
        self.loading = True
        self.stack.set_visible_child(self.views[identity].get_parent())
        self.list.select_row(self.rows[identity])
        self.loading = False
        self.views[identity].grab_focus()
        self.set_title(self.title(identity) + " · 云写字板")

    def on_row(self, _, row):
        if self.loading or not row or row.identity == self.active:
            return
        if self.save():
            self.select(row.identity)
        else:
            self.loading = True
            self.list.select_row(self.rows[self.active])
            self.loading = False

    def move(self, step):
        if self.save():
            order = self.order()
            self.select(order[(order.index(self.active) + step) % len(order)])

    def buffer(self):
        return self.views[self.active].get_buffer()

    def text(self):
        buffer = self.buffer()
        return buffer.get_text(buffer.get_start_iter(), buffer.get_end_iter(), True)

    def on_change(self, *_):
        self.last_edit = time.monotonic()
        self.first_edit = self.first_edit or self.last_edit
        if not self.dirty:
            self.say("正在编辑…")
        self.dirty = True

    def save(self):
        if not self.dirty:
            return True
        identity = self.active or notes.new_id()
        try:
            self.store.update(identity, self.title(self.active), self.text())
        except (notes.NotesError, OSError) as error:
            self.say("未保存 · %s" % error)
            self.first_edit = self.last_edit = time.monotonic() + 2
            return False
        self.dirty, self.first_edit = False, 0
        if not self.active:
            self.views[identity] = self.views.pop("")
            self.refresh(identity)
        self.changed()
        return True

    def changed(self):
        if self.settings.enabled:
            self.first_change = self.first_change or time.monotonic()
            self.next_sync = min(self.first_change + 3, time.monotonic() + 0.5)
        self.say("已保存到本机 · 等待同步" if self.settings.enabled else "已保存到本机")

    def put(self, identity, title, text):
        self.store.update(identity, title, text)
        self.changed()
        self.refresh(identity)

    # ---- 命令 ----
    def ask_name(self, heading, value, done):
        entry = Gtk.Entry(text=value, activates_default=True)
        dialog = Adw.AlertDialog(heading=heading, extra_child=entry, default_response="ok", close_response="cancel")
        dialog.add_response("cancel", "取消")
        dialog.add_response("ok", "确定")
        dialog.set_response_appearance("ok", Adw.ResponseAppearance.SUGGESTED)

        def answer(_, response):
            title = entry.get_text().strip()
            if response == "ok" and title:
                self.guard(done, title)
        dialog.connect("response", answer)
        dialog.present(self)
        entry.grab_focus()

    def on_new(self):
        if self.save():
            self.ask_name("新建笔记", "新笔记", lambda title: self.put(notes.new_id(), title, ""))

    def on_rename(self):
        if self.save():
            identity = self.active or notes.new_id()
            self.ask_name("改名", self.title(self.active), lambda title: self.put(
                identity, title, self.store.book[identity].text if identity in self.store.book else ""))

    def on_delete(self):
        if not self.active or not self.save():
            return
        identity = self.active
        dialog = Adw.AlertDialog(heading="删除「%s」？" % self.title(identity),
                                 body="开启云同步后，其他设备上的这篇笔记也会删除。可以从「恢复历史副本」找回。")
        dialog.add_response("cancel", "取消")
        dialog.add_response("delete", "删除")
        dialog.set_response_appearance("delete", Adw.ResponseAppearance.DESTRUCTIVE)
        dialog.connect("response", lambda _, answer: answer == "delete" and self.guard(self.put, identity, "", ""))
        dialog.present(self)

    def on_history(self):
        if not self.save():
            return
        notes.require(self.store.history, "当前没有可恢复的历史副本")
        listing = Gtk.ListBox(css_classes=["boxed-list"], selection_mode=Gtk.SelectionMode.NONE)
        dialog = Adw.AlertDialog(heading="恢复历史副本", body="点一项，会恢复成一篇新笔记。")
        for _, version, saved, title in self.store.history:
            row = Adw.ActionRow(title=title, use_markup=False, activatable=True,
                                subtitle=time.strftime("%m-%d %H:%M:%S", time.localtime(saved)))
            row.version = version
            listing.append(row)

        def restore(_, row):
            dialog.close()

            def work():
                text = notes.read_file(self.store.body(row.version))
                notes.require(text is not None, "这份历史副本的文件已不存在")
                title = row.get_title()
                self.put(notes.new_id(), title + "（恢复）" if notes.units(title) <= 120 else title, text)
            self.guard(work)
        listing.connect("row-activated", restore)
        dialog.set_extra_child(Gtk.ScrolledWindow(child=listing, min_content_height=300, min_content_width=360))
        dialog.add_response("cancel", "取消")
        dialog.present(self)

    def on_import(self):
        if not self.save():
            return

        def done(dialog, result):
            try:
                path = dialog.open_finish(result).get_path()
            except GLib.Error:
                return

            def work():
                notes.require(path, "只能导入本机文件")
                text = notes.read_file(path)
                notes.require(text is not None, "文件不存在")
                self.put(notes.new_id(), os.path.basename(path), text.removeprefix("\ufeff"))
            self.guard(work)
        Gtk.FileDialog(title="导入 UTF-8 文本").open(self, None, done)

    def on_export(self):
        if not self.save():
            return
        text = self.text()

        def done(dialog, result):
            try:
                path = dialog.save_finish(result).get_path()
            except GLib.Error:
                return
            self.guard(lambda: (notes.require(path, "只能导出到本机"), notes.write_file(path, text)))
        name = self.title(self.active).replace("/", "_")
        Gtk.FileDialog(title="导出笔记", initial_name=name if name.endswith(".txt") else name + ".txt").save(
            self, None, done)

    def on_save(self):
        if self.save():
            self.next_sync = 0
            if not self.settings.enabled:
                self.say("已保存到本机")

    def on_find(self):
        shown = not self.finder.get_reveal_child()
        self.finder.set_reveal_child(shown)
        (self.find_text if shown else self.views[self.active]).grab_focus()

    def find_next(self):
        term, buffer = self.find_text.get_text(), self.buffer()
        if not term:
            return False
        flags = Gtk.TextSearchFlags.TEXT_ONLY | Gtk.TextSearchFlags.CASE_INSENSITIVE
        bounds = buffer.get_selection_bounds()
        start = bounds[1] if bounds else buffer.get_iter_at_mark(buffer.get_insert())
        found = start.forward_search(term, flags, None) or buffer.get_start_iter().forward_search(term, flags, None)
        if not found:
            self.say("没有找到「%s」" % term)
            return False
        buffer.select_range(*found)
        self.views[self.active].scroll_to_mark(buffer.get_insert(), 0.1, False, 0, 0)
        return True

    def replace(self):
        buffer = self.buffer()
        bounds, term = buffer.get_selection_bounds(), self.find_text.get_text()
        if bounds and term and buffer.get_text(*bounds, True).lower() == term.lower():
            buffer.begin_user_action()
            buffer.delete_selection(True, True)
            buffer.insert_at_cursor(self.replace_text.get_text())
            buffer.end_user_action()
        self.find_next()

    def replace_all(self):
        term, buffer, count = self.find_text.get_text(), self.buffer(), 0
        if not term:
            return
        flags = Gtk.TextSearchFlags.TEXT_ONLY | Gtk.TextSearchFlags.CASE_INSENSITIVE
        buffer.begin_user_action()
        position = buffer.get_start_iter()
        while found := position.forward_search(term, flags, None):
            position, end = found
            buffer.delete(position, end)
            buffer.insert(position, self.replace_text.get_text())
            count += 1
        buffer.end_user_action()
        self.say("已替换 %d 处" % count)

    def on_key(self, _, key, __, state):
        from gi.repository import Gdk
        if state & Gdk.ModifierType.CONTROL_MASK and key in (Gdk.KEY_Tab, Gdk.KEY_ISO_Left_Tab):
            self.guard(self.move, -1 if state & Gdk.ModifierType.SHIFT_MASK else 1)
            return True
        if key == Gdk.KEY_Escape and self.finder.get_reveal_child():
            self.on_find()
            return True
        return False

    # ---- 云同步 ----
    def on_settings(self):
        if not self.save():
            return
        group = Adw.PreferencesGroup(description="使用腾讯云 COS。凭据存入本机系统钥匙串，笔记正文以明文存放在您的存储桶中。")
        enabled = Adw.SwitchRow(title="启用云同步", active=self.settings.enabled)
        accelerate = Adw.SwitchRow(title="全球加速", subtitle="需先在存储桶开通，按量计费",
                                   active=self.settings.accelerate)
        bucket = Adw.EntryRow(title="存储桶，如 notes-1250000000", text=self.settings.bucket)
        region = Adw.EntryRow(title="地域，如 ap-guangzhou", text=self.settings.region)
        access = Adw.EntryRow(title="SecretId", text=self.settings.access)
        secret = Adw.PasswordEntryRow(title="SecretKey", text=self.settings.secret)
        feedback = Gtk.Label(wrap=True, margin_bottom=8, visible=False)
        test = Gtk.Button(label="测试连接", margin_top=10)
        for row in (enabled, bucket, region, access, secret, accelerate):
            group.add(row)
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, width_request=380)
        for child in (feedback, group, test):
            box.append(child)
        dialog = Adw.AlertDialog(heading="云同步设置", extra_child=box, close_response="cancel")
        for name, label in (("cancel", "取消"), ("ok", "保存")):
            dialog.add_response(name, label)

        def read():
            return notes.Settings(enabled.get_active(), accelerate.get_active(), *(
                row.get_text().strip() for row in (bucket, region, access, secret)))

        def show(text):
            feedback.set_text(text)
            feedback.set_visible(True)
            return False

        def on_test(_):
            settings = read()

            def work():
                try:
                    client = notes.Cos(settings)
                    client.list()
                    text = ("连接成功" if client.settings.accelerate == settings.accelerate
                            else "连接成功，但存储桶未开启全球加速")
                except notes.NotesError as error:
                    text = str(error)
                GLib.idle_add(show, text)
            show("正在连接…")
            threading.Thread(target=work, daemon=True).start()
        test.connect("clicked", on_test)

        def answer(_, response):
            if response != "ok":
                return
            settings = read()
            try:
                save_settings(settings)
            except notes.NotesError as error:
                show(str(error))
                GLib.idle_add(dialog.present, self)  # 保留已填内容，改正后可再次保存。
                return
            self.settings, self.sync = settings, notes.Sync()
            self.generation += 1
            self.running, self.failures, self.next_sync, self.region_until = False, 0, 0, 0
            self.first_change = time.monotonic() if settings.enabled else 0
            self.say("等待同步" if settings.enabled else "仅保存在这台电脑")
        dialog.connect("response", answer)
        dialog.present(self)

    def start_sync(self):
        now = time.monotonic()
        self.next_sync = now + (2 if self.is_active() else 30 if now - self.last_edit < 300 else 300)
        self.first_change, self.running = 0, True
        generation, sync, device = self.generation, self.sync, self.store.device
        settings = copy.copy(self.settings)
        settings.accelerate = settings.accelerate and now >= self.region_until
        snapshot, baseline = dict(self.store.book), notes.manifest(self.store.book)

        def work():
            book = error = None
            regional = False
            try:
                client = notes.Cos(settings)
                book = sync.run(client, device, snapshot)
                regional = settings.accelerate and not client.settings.accelerate
            except notes.NotesError as problem:
                error = str(problem)
            except Exception as problem:  # 网络线程不能无声退出。
                error = "同步失败（%s）" % type(problem).__name__
            GLib.idle_add(self.synced, generation, baseline, book, error, regional)
        threading.Thread(target=work, daemon=True).start()

    def synced(self, generation, baseline, book, error, regional):
        if generation != self.generation:  # 结果属于修改设置之前的存储桶。
            return False
        self.running = False
        if regional:
            self.region_until = time.monotonic() + 900
        if error:
            self.failures = min(6, self.failures + 1)
            self.next_sync = time.monotonic() + 2 ** self.failures
            self.say(error + " · 将自动重试")
            return False
        self.failures = 0
        if self.dirty or baseline != notes.manifest(self.store.book):
            return False  # 同步期间又有输入，绝不覆盖，下一轮再合并。
        if notes.manifest(book) != baseline:
            changed = {i for i, note in self.store.book.items() if i in book and book[i].version != note.version}
            try:
                self.store.commit(book)
            except notes.NotesError as problem:
                self.say(str(problem))
                return False
            for identity in changed & set(self.views):
                self.stack.remove(self.views.pop(identity).get_parent())
            self.refresh(self.active)
        self.say("已同步 · 腾讯云 COS" + ("（地域直连）" if self.region_until > time.monotonic() else ""))
        return False

    def tick(self):
        now = time.monotonic()
        if self.dirty and (now - self.last_edit >= 0.35 or now - self.first_edit >= 3):
            self.save()
        if self.settings.enabled and not self.running and now >= self.next_sync:
            self.start_sync()
        return True

    def on_focus(self, *_):
        if self.is_active():
            self.next_sync = 0
        else:
            self.save()

    def on_close(self, *_):
        if not self.save():
            self.alert("本机保存失败，请先复制未保存的内容。")
            return True
        self.guard(notes.write_file, paths.NOTES + "/selected", self.active)
        if self.settings.enabled and (self.first_change or self.running):
            if not self.running:
                self.start_sync()
            self.set_visible(False)
            app, end = self.get_application(), time.monotonic() + 8
            app.hold()

            def finish():
                if self.get_visible():  # 等待上传时又被打开。
                    app.release()
                    return False
                if self.running and time.monotonic() < end:
                    return True
                app.release()
                self.destroy()
                return False
            GLib.timeout_add(100, finish)
            return True
        return False


def main(toggle=False):
    app = Adw.Application(application_id="io.mouselogi.Notes",
                          flags=Gio.ApplicationFlags.HANDLES_COMMAND_LINE)

    def command(_, line):
        window = next((w for w in app.get_windows() if isinstance(w, Window)), None)
        if window and "--toggle" in line.get_arguments() and window.get_visible():
            window.close()
        else:
            try:
                (window or Window(app)).present()
            except (notes.NotesError, OSError) as error:
                failed = Adw.ApplicationWindow(application=app, title="云写字板", default_width=420, default_height=260)
                failed.set_content(Adw.StatusPage(title="无法打开笔记", description=str(error)))
                failed.present()
        return 0
    app.connect("command-line", command)
    GLib.set_prgname("io.mouselogi.Notes")
    return app.run(["mouselogi-notes"] + (["--toggle"] if toggle else []))
