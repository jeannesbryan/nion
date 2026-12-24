project(
  'nion',
  'c',
  version: files('release/manifest/NION_VERSION'),
  meson_version: '>= 0.61.0',
  default_options: [
    'c_std=c17',
    'warning_level=3',
    'buildtype=release',
  ],
)

fs = import('fs')
gnome = import('gnome')

release_status = fs.read('release/manifest/RELEASE_STATUS').strip()
appstream_release_type = fs.read('release/manifest/APPSTREAM_RELEASE_TYPE').strip()
# The AppStream <release> date is a release fact like the version: it lives in the
# manifest so it cannot be forgotten in the template. It used to be the literal
# 2026-11-01, which shipped unchanged in 2.3.14 and 2.3.15.
# Shape check with substring/to_int only (no str.split): the project declares
# meson >= 0.61.0 and split arrived later. to_int() makes a non-numeric field a
# configure error instead of a substituted value nobody looked at.
release_date = fs.read('release/manifest/RELEASE_DATE').strip()
if release_date.substring(4, 5) != '-' or release_date.substring(7, 8) != '-'
  error('release/manifest/RELEASE_DATE must be YYYY-MM-DD, got: ' + release_date)
endif
if release_date.substring(0, 4).to_int() < 2000 or release_date.substring(0, 4).to_int() > 2100 or release_date.substring(5, 7).to_int() < 1 or release_date.substring(5, 7).to_int() > 12 or release_date.substring(8, 10).to_int() < 1 or release_date.substring(8, 10).to_int() > 31
  error('release/manifest/RELEASE_DATE is not a plausible date (want YYYY-MM-DD, month 1-12, day 1-31): ' + release_date)
endif
# Month length is not checked here (meson has no calendar); scripts/manifest.sh
# round-trips the value through `date -d` and rejects e.g. 2026-02-30, and that
# loader runs before every script that produces an artifact.
tor_browser_version = fs.read('release/manifest/TOR_BROWSER_VERSION').strip()
tor_daemon_version = fs.read('release/manifest/TOR_DAEMON_VERSION').strip()
gtk_min_version = fs.read('release/manifest/GTK_MIN_VERSION').strip()
webkitgtk_min_version = fs.read('release/manifest/WEBKITGTK_MIN_VERSION').strip()
gtk_tested_version = fs.read('release/manifest/GTK_TESTED_VERSION').strip()
webkitgtk_tested_version = fs.read('release/manifest/WEBKITGTK_TESTED_VERSION').strip()
glib_tested_version = fs.read('release/manifest/GLIB_TESTED_VERSION').strip()
glibc_floor = fs.read('release/manifest/GLIBC_FLOOR').strip()

gtk_dep = dependency('gtk4', version: '>=' + gtk_min_version)
webkit_dep = dependency('webkitgtk-6.0', version: '>=' + webkitgtk_min_version)
gio_dep = dependency('gio-2.0')
soup_dep = dependency('libsoup-3.0')
# Reading list reads what the page says about itself, so it needs the JavaScript
# core type that evaluate_javascript() hands back.
jsc_dep = dependency('javascriptcoregtk-6.0')

nion_resources = gnome.compile_resources(
  'nion-resources',
  'data/nion.gresource.xml',
  source_dir: 'data',
  c_name: 'nion',
)

conf = configuration_data()
conf.set_quoted('NION_VERSION', meson.project_version())
conf.set_quoted('NION_RELEASE_STATUS', release_status)
conf.set_quoted('NION_TOR_BROWSER_BUNDLE_VERSION', tor_browser_version)
conf.set_quoted('NION_TOR_DAEMON_VERSION', tor_daemon_version)
conf.set_quoted('NION_GTK_TESTED_VERSION', gtk_tested_version)
conf.set_quoted('NION_WEBKITGTK_TESTED_VERSION', webkitgtk_tested_version)
conf.set_quoted('NION_GLIB_TESTED_VERSION', glib_tested_version)
conf.set_quoted('NION_GLIBC_FLOOR', glibc_floor)
configure_file(output: 'config.h', configuration: conf)

metainfo_conf = configuration_data()
metainfo_conf.set('NION_VERSION', meson.project_version())
metainfo_conf.set('APPSTREAM_RELEASE_TYPE', appstream_release_type)
metainfo_conf.set('RELEASE_DATE', release_date)
nion_metainfo = configure_file(
  input: 'data/io.github.jeannesbryan.Nion.metainfo.xml.in',
  output: 'io.github.jeannesbryan.Nion.metainfo.xml',
  configuration: metainfo_conf,
)

executable(
  'nion',
  'src/main.c',
  'src/util.c',
  'src/find-label.c',
  'src/tab-count-label.c',
  'src/memory-report.c',
  'src/bookmark-transfer.c',
  'src/shortcuts.c',
  'src/reader.c',
  'src/scroll.c',
  'src/link-preview.c',
  'src/tab-groups.c',
  'src/onion-auth.c',
  'src/tor-argv.c',
  'src/navigation.c',
  'src/load-error.c',
  'src/per-site.c',
  'src/content-filter.c',
  'src/permission.c',
  'src/privacy.c',
  'src/tor-core.c',
  'src/network.c',
  'src/session.c',
  'src/tabs.c',
  'src/webview.c',
  'src/bookmarks.c',
  'src/history.c',
  'src/autocomplete.c',
  'src/tor-status.c',
  'src/reading-list.c',
  'src/tab-filter.c',
  'src/idn-guard.c',
  'src/idn-banner.c',
  'src/page-resources.c',
  'src/privacy-dashboard.c',
  'src/data-saver.c',
  'src/downloads.c',
  'src/settings.c',
  'src/site-data.c',
  'src/bridge.c',
  'src/app.c',
  'src/ui.c',
  nion_resources,
  include_directories: include_directories('.'),
  dependencies: [gtk_dep, webkit_dep, gio_dep, soup_dep, jsc_dep],
  install: true,
)

install_data(
  'data/io.github.jeannesbryan.Nion.desktop',
  install_dir: get_option('datadir') / 'applications',
)

install_data(
  'data/nion.svg',
  install_dir: get_option('datadir') / 'icons' / 'hicolor' / 'scalable' / 'apps',
  rename: 'io.github.jeannesbryan.Nion.svg',
)

install_data(
  nion_metainfo,
  install_dir: get_option('datadir') / 'metainfo',
)

install_data(
  'LICENSE',
  install_dir: get_option('datadir') / 'licenses' / 'nion',
)

install_data(
  'THIRD_PARTY_NOTICES.md',
  install_dir: get_option('datadir') / 'doc' / 'nion',
)
