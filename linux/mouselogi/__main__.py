"""只负责两个窗口。后台和托盘是 src 目录下的 C 程序。"""
import sys

if "--notes" in sys.argv:
    from .notes_ui import main
    sys.exit(main("--toggle" in sys.argv))
from .settings_ui import main
sys.exit(main())
