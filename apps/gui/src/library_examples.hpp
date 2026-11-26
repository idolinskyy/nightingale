#pragma once

// The label of a file dialog filter must not wrap "*.слв" in parentheses.
// Qt 6 splits that form on spaces and then matches no files.
inline constexpr const char *kProgramFileFilter = "*.слв;;*.слвб;;Усі файли (*)";

struct LibraryExample {
  const char *title;
  const char *file;
};

inline constexpr LibraryExample kLibraryExamples[] = {
  {"Привітання", "привітання.слв"}, {"Можливості", "можливості.слв"},
  {"Арифметика", "арифметика.слв"}, {"Квадратне рівняння", "квадратне.слв"},
  {"Метод Гауса", "гаус.слв"},      {"Логіка", "логіка.слв"},
  {"Цикли", "цикли.слв"},           {"Дії", "дії.слв"},
  {"Фігури", "фігури.слв"},         {"Кілька файлів", "включення.слв"},
  {"Списки", "списки.слв"},         {"Записи", "записи.слв"},
  {"Методи", "методи.слв"},         {"Відбір", "відбір.слв"},
  {"Текст", "текст.слв"},           {"Введення", "введення.слв"},
};
