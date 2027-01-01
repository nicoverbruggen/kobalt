#pragma once

#include <QChar>
#include <QtGlobal>

namespace kobalt {
// Counting policy, independent of pagination. Letter/number runs
// form words. Marks and format characters continue a run; one internal
// apostrophe or hyphen joins it. Han and kana letters count individually.
// This is a count of text units, without dictionary segmentation for Thai
// or Japanese. Changing these rules requires a new document-cache version.
class LogicalWordCounter
{
public:
    // Count consecutive ASCII letter and number runs in one batch. Keep
    // connectors and Unicode on the ordinary state machine.
    void appendRun(const char32_t *text, int length)
    {
        while (length >= 16) {
            unsigned special = 0;
            unsigned letters[17];
            letters[0] = inWord_;
            for (int i = 0; i < 16; ++i) {
                const unsigned c = text[i];
                special |= (c >= 128) | asciiConnector(c);
                letters[i + 1] = asciiLetterOrNumber(c);
            }
            if (special) {
                for (int i = 0; i < 16; ++i)
                    append(text[i]);
            } else {
                unsigned starts = 0;
                for (int i = 1; i <= 16; ++i)
                    starts += letters[i] & !letters[i - 1];
                words_ += starts;
                inWord_ = letters[16];
                connector_ = false;
            }
            text += 16;
            length -= 16;
        }
        for (int i = 0; i < length; ++i)
            append(text[i]);
    }

    void append(char32_t character)
    {
        const auto value = uint(character);
        if (value < 128) {
            if (asciiLetterOrNumber(value)) {
                letter();
            } else if (asciiConnector(value)) {
                connector();
            } else {
                boundary();
            }
            return;
        }
        const auto category = QChar::category(value);
        if (category == QChar::Mark_NonSpacing || category == QChar::Mark_SpacingCombining
            || category == QChar::Mark_Enclosing || category == QChar::Other_Format) {
            return;
        }
        if (value == 0x2019 || value == 0x2010 || value == 0x2011) {
            connector();
            return;
        }
        if (QChar::isLetterOrNumber(value)) {
            const auto script = QChar::script(value);
            if (script == QChar::Script_Han || script == QChar::Script_Hiragana
                || script == QChar::Script_Katakana) {
                ++words_;
                boundary();
            } else {
                letter();
            }
        } else {
            boundary();
        }
    }

    void boundary()
    {
        inWord_ = false;
        connector_ = false;
    }

    qint64 words() const { return words_; }

private:
    static bool asciiLetterOrNumber(unsigned c)
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    }

    static bool asciiConnector(unsigned c) { return c == '\'' || c == '-'; }

    void letter()
    {
        if (!inWord_) {
            ++words_;
        }
        inWord_ = true;
        connector_ = false;
    }

    void connector()
    {
        if (connector_) {
            boundary();
        } else {
            connector_ = inWord_;
        }
    }

    qint64 words_ = 0;
    bool inWord_ = false;
    bool connector_ = false;
};
} // namespace kobalt
