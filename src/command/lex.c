/**
 * @file command/lex.c
 * @brief Lexemes of values, JSON and flecs script, which the shell output and the console color.
 */

#include "command.h"
#include <string.h>

bool box_command_is_space(
    char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

bool box_command_is_digit(
    char c)
{
    return c >= '0' && c <= '9';
}

bool box_command_is_alpha(
    char c)
{
    unsigned char u = (unsigned char)c;

    return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || u == '_' || u >= 0x80;
}

bool box_command_is_word(
    char c)
{
    return box_command_is_alpha(c) || box_command_is_digit(c) || c == '.';
}

int32_t box_command_lex_string(
    const char *text,
    int32_t at,
    int32_t len)
{
    char quote = text[at];
    at ++;
    while (at < len && text[at] != quote) {
        at += text[at] == '\\' && at + 1 < len ? 2 : 1;
    }

    return at < len ? at + 1 : len;
}

void box_command_lex_next(
    const char *text,
    int32_t at,
    int32_t len,
    box_command_lex_t *out)
{
    char c = text[at], next = at + 1 < len ? text[at + 1] : '\0';
    bool after_word = at > 0 && box_command_is_word(text[at - 1]);
    out->start = at;
    if (c == '/' && next == '/') {
        out->kind = BoxLexComment;
        at = len;
    } else if (c == '/' && next == '*') {
        const char *end = at + 2 < len ? strstr(&text[at + 2], "*/") : NULL;
        out->kind = BoxLexComment;
        at = end && end - text + 2 <= len ? (int32_t)(end - text) + 2 : len;
    } else if (c == '"' || c == '`') {
        out->kind = BoxLexString;
        at = box_command_lex_string(text, at, len);
    } else if (!after_word && (box_command_is_digit(c) ||
        ((c == '-' || c == '+' || c == '.') && box_command_is_digit(next))))
    {
        out->kind = BoxLexNumber;
        at ++;
        while (at < len && (box_command_is_word(text[at]) || ((text[at] == '-' ||
            text[at] == '+') && (text[at - 1] == 'e' || text[at - 1] == 'E'))))
        {
            at ++;
        }
    } else if (box_command_is_alpha(c)) {
        out->kind = BoxLexWord;
        while (at < len && box_command_is_word(text[at])) {
            at ++;
        }
    } else {
        out->kind = BoxLexOther;
        at ++;
    }

    out->end = at;
}

bool box_command_lex_is(
    const char *text,
    const box_command_lex_t *lex,
    const char *word)
{
    int32_t len = lex->end - lex->start;

    return (int32_t)strlen(word) == len && !strncmp(&text[lex->start], word, (size_t)len);
}
