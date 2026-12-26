#ifndef TRANSLATION_H
#define TRANSLATION_H

/// Marks a text that is shown later through _(), such as an entry of a table, so that
/// scripts/update-locale.py puts it in the translation template. It does not translate anything itself.
#define N_(msgid) msgid

#endif // TRANSLATION_H
