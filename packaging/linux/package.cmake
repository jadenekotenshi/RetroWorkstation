# SPDX-License-Identifier: GPL-2.0-or-later
# Menu entry, icon and Debian package. tools/deb.sh makes the package.
include(GNUInstallDirs)
set(here ${CMAKE_CURRENT_LIST_DIR})
set(id io.github.jadenekotenshi.RetroWorkstation)
set_target_properties(RetroWorkstation PROPERTIES OUTPUT_NAME retroworkstation INSTALL_RPATH "")
install(FILES ${here}/${id}.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES ${here}/../macos/icon.svg RENAME ${id}.svg
  DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES ${here}/icon-128.png RENAME ${id}.png
  DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/128x128/apps)
install(FILES ${here}/copyright DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/retroworkstation)

set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGE_NAME retroworkstation)
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_STRIP_FILES ON)
set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS
  OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_RELEASE 1)
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Jade Nekotenshi <jadenekotenshi@users.noreply.github.com>")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE https://github.com/jadenekotenshi/RetroWorkstation)
set(CPACK_DEBIAN_PACKAGE_SECTION otherosfs)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)          # Qt and the C++ library, as the program uses them
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS qemu-utils) # qemu-img, for lemus that come without it
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "desktop frontend for the lemu emulator of vintage computers")
set(CPACK_PACKAGE_DESCRIPTION
"Pick a workstation and its operating system, and RetroWorkstation sets up the
machine, disks, firmware and network for it. It has templates for NeXT, Sun,
SGI, HP, IBM, DEC, Apple and other systems, and shows the guest's screen.

VMs run in lemu, a QEMU fork, or in IRIS, es40 or Previous. The emulators are
not in this package, and neither are ROMs, disks or operating systems.")
include(CPack)
