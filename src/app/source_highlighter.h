#pragma once

#include <QSyntaxHighlighter>
#include <QColor>
#include <QTextDocument>
#include <QRegularExpression>
#include <QTextCharFormat>

// lightweight syntax coloring without altering the actual source text
class SourceHighlighter final : public QSyntaxHighlighter {
public:
    explicit SourceHighlighter(QTextDocument *doc) : QSyntaxHighlighter(doc) {}
    void setLanguage(bool css) { css_ = css; rehighlight(); }
    void setDark(bool dark) { dark_ = dark; rehighlight(); }
protected:
    void highlightBlock(const QString &text) override {
        auto paint = [&](const QString &pattern, const QColor &color) {
            QTextCharFormat format; format.setForeground(color);
            auto matches = QRegularExpression(pattern).globalMatch(text);
            while (matches.hasNext()) {
                const auto m = matches.next();
                setFormat(m.capturedStart(), m.capturedLength(), format);
            }
        };
        const QColor name = dark_ ? QColor("#80b6ff") : QColor("#075a9e");
        const QColor literal = dark_ ? QColor("#a4da92") : QColor("#287337");
        const QColor attr = dark_ ? QColor("#e9b979") : QColor("#8d430b");
        const QColor comment = dark_ ? QColor("#8d99aa") : QColor("#78818b");
        if(css_) {
            paint(R"([.#]?[\w-]+(?=\s*\{))",name);
            paint(R"([\w-]+(?=\s*:))",attr);
            paint(R"(#[0-9a-fA-F]+|\b\d+(?:\.\d+)?(?:px|em|rem|%|pt)?\b)",literal);
        } else {
            paint(R"(</?[\w:.-]+|/?>)",name);
            paint(R"([\w:.-]+(?=\s*=))",attr);
            paint(R"(&[\w#]+;)",attr);
        }
        paint(R"("[^"]*"|'[^']*')",literal);
        const QString begin = css_ ? "/*" : "<!--", end = css_ ? "*/" : "-->";
        QTextCharFormat cf; cf.setForeground(comment);
        setCurrentBlockState(0);
        int from = previousBlockState()==1 ? 0 : text.indexOf(begin);
        while(from>=0) {
            int to=text.indexOf(end,from+(previousBlockState()==1&&from==0?0:begin.size()));
            if(to<0) { setFormat(from,text.size()-from,cf); setCurrentBlockState(1); break; }
            to+=end.size(); setFormat(from,to-from,cf);
            from=text.indexOf(begin,to);
        }
    }
private:
    bool css_ = false;
    bool dark_ = false;
};
