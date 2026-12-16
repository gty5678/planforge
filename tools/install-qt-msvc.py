"""Install the CI kit from Qt's compiler-specific Windows repository."""
import sys
from aqt import main
from aqt.archives import QtArchives


if __name__ == "__main__":
    # aqtinstall 3.3.0 requests qt6_6120/qt6_6120 on Windows. Qt now
    # publishes the MSVC package under qt6_6120/qt6_6120_msvc2022_64.
    # Limit this workaround to this installer process and fixed kit.
    if len(sys.argv) != 2:
        sys.exit("Usage: install-qt-msvc.py OUTPUT_DIRECTORY")
    QtArchives._arch_ext = lambda self: "_msvc2022_64"
    sys.argv[1:] = ["install-qt", "windows", "desktop", "6.12.0",
                    "win64_msvc2022_64", "--outputdir", sys.argv[1]]
    sys.exit(main())
