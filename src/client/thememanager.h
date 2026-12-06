#ifndef THEMEMANAGER_H
#define THEMEMANAGER_H

#include <QColor>
#include <QString>

/*!
 * Application-wide light/dark theme switch.
 *
 * Since v2.18 both themes are generated from ONE stylesheet template and
 * two palettes of design tokens (background, surface, primary, ...), so
 * a new widget style is written once and is automatically right in both
 * modes - the old build kept two hand-maintained 150-line copies that had
 * already drifted apart.  Widgets that paint themselves (restaurant
 * cards, the order tracker, list delegates) read the same tokens through
 * color().
 *
 * Widgets opt into a style class either by objectName (code-built
 * windows) or with the dynamic property `uiClass` (Designer forms, where
 * the objectName must stay unique and is needed for auto-connections).
 */
class ThemeManager
{
public:
    static void init();                     //!< apply the persisted theme
    static void apply(const QString &name); //!< "light" or "dark"
    static void toggle();
    static QString current();
    static bool isDark();

    //! Design token of the active theme, e.g. color("primary").
    static QColor color(const char *token);

private:
    static QString s_current;
    static QString styleSheetFor(const QString &name);
};

#endif // THEMEMANAGER_H
