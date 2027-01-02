/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/qt/qt_color_scheme_gtk.h"

#include <gio/gio.h>
#include <gtk/gtk.h>

#include <QGuiApplication>
#include <QStyleHints>

namespace xe {
namespace ui {

static constexpr char kPortalName[] = "org.freedesktop.portal.Desktop";
static constexpr char kPortalPath[] = "/org/freedesktop/portal/desktop";
static constexpr char kSettingsInterface[] = "org.freedesktop.portal.Settings";
static constexpr char kAppearanceNamespace[] = "org.freedesktop.appearance";
static constexpr char kColorSchemeKey[] = "color-scheme";

static bool IsDark(GVariant* value) {
  value = g_variant_ref(value);

  while (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
    GVariant* child = g_variant_get_variant(value);
    g_variant_unref(value);
    value = child;
  }

  const bool is_dark = g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32) &&
                       g_variant_get_uint32(value) == 1;
  g_variant_unref(value);
  return is_dark;
}

static void PreferDarkTheme(bool is_dark) {
  GtkSettings* settings = gtk_settings_get_default();

  if (!settings) {
    return;
  }

  g_object_set(settings, "gtk-application-prefer-dark-theme", gboolean(is_dark),
               nullptr);
  // Qt only notices the first change of the GTK setting.
  QGuiApplication::styleHints()->setColorScheme(
      is_dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
}

static void OnSettingChanged(GDBusConnection* connection, const gchar* sender,
                             const gchar* path, const gchar* interface_name,
                             const gchar* signal, GVariant* parameters,
                             gpointer user_data) {
  if (!g_variant_is_of_type(parameters, G_VARIANT_TYPE("(ssv)"))) {
    return;
  }

  const gchar* setting_namespace;
  const gchar* key;
  GVariant* value;
  g_variant_get(parameters, "(&s&sv)", &setting_namespace, &key, &value);

  if (g_str_equal(setting_namespace, kAppearanceNamespace) &&
      g_str_equal(key, kColorSchemeKey)) {
    PreferDarkTheme(IsDark(value));
  }

  g_variant_unref(value);
}

void FollowDesktopColorScheme() {
  GDBusConnection* connection =
      g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);

  if (!connection) {
    return;
  }

  g_dbus_connection_signal_subscribe(
      connection, kPortalName, kSettingsInterface, "SettingChanged",
      kPortalPath, kAppearanceNamespace, G_DBUS_SIGNAL_FLAGS_NONE,
      OnSettingChanged, nullptr, nullptr);

  GVariant* result = g_dbus_connection_call_sync(
      connection, kPortalName, kPortalPath, kSettingsInterface, "Read",
      g_variant_new("(ss)", kAppearanceNamespace, kColorSchemeKey),
      G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 500, nullptr, nullptr);

  if (!result) {
    return;
  }

  GVariant* value = g_variant_get_child_value(result, 0);

  if (IsDark(value)) {
    PreferDarkTheme(true);
  }

  g_variant_unref(value);
  g_variant_unref(result);
}

}  // namespace ui
}  // namespace xe
