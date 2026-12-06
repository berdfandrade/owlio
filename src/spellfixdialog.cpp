#include "spellfixdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>
#include <algorithm>

namespace {
QString q(const std::u32string& s) { return QString::fromStdU32String(s); }
}  // namespace

SpellFixDialog::SpellFixDialog(Speller& speller, QWidget* parent) : QDialog(parent), speller_(speller) {
    setWindowTitle(tr("Correct Spelling"));
    setMinimumSize(560, 460);

    heading_ = new QLabel;
    heading_->setObjectName("tituloDialogo");
    auto* hint = new QLabel(tr("Checked words get the suggestion everywhere they appear. Names, places and slang "
                               "from your story belong in the Script Dictionary, which is never corrected."));
    hint->setObjectName("subtituloDialogo");
    hint->setWordWrap(true);

    // O dicionário em uso começa como o do sublinhado; trocar aqui refaz a lista.
    language_ = new QComboBox;
    language_->addItem(tr("Portuguese (Brazil)"), static_cast<int>(Speller::Language::Portuguese));
    language_->addItem(tr("English (US)"), static_cast<int>(Speller::Language::English));
    language_->setCurrentIndex(speller_.dictionaryLanguage() == ScriptLanguage::Portuguese ? 0 : 1);
    auto* languageRow = new QHBoxLayout;
    languageRow->addWidget(new QLabel(tr("Dictionary")));
    languageRow->addWidget(language_);
    languageRow->addStretch(1);

    auto* list = new QWidget;
    list->setObjectName("listaCorrecoes");
    rowsLayout_ = new QVBoxLayout(list);
    rowsLayout_->setContentsMargins(12, 8, 12, 8);
    rowsLayout_->setSpacing(2);
    auto* scroll = new QScrollArea;
    scroll->setObjectName("rolagemCorrecoes");
    scroll->setWidget(list);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    apply_ = new QPushButton;
    apply_->setObjectName("primarioBotao");
    auto* cancel = new QPushButton(tr("Cancel"));
    for (QPushButton* b : {apply_, cancel}) b->setMinimumSize(110, 36);
    auto* bottom = new QHBoxLayout;
    bottom->setSpacing(8);
    bottom->addStretch(1);
    bottom->addWidget(apply_);
    bottom->addWidget(cancel);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(24, 22, 24, 20);
    root->setSpacing(12);
    root->addWidget(heading_);
    root->addWidget(hint);
    root->addLayout(languageRow);
    root->addWidget(scroll, 1);
    root->addLayout(bottom);

    connect(language_, &QComboBox::currentIndexChanged, this, [this] {
        speller_.setLanguage(static_cast<Speller::Language>(language_->currentData().toInt()));
        reload();
    });
    connect(apply_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    reload();
    apply_->setDefault(true);
}

void SpellFixDialog::reload() {
    while (QLayoutItem* item = rowsLayout_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    rows_.clear();
    std::vector<Speller::Misspelling> words = speller_.misspellings();
    // Primeiro os erros comuns, depois as palavras da história, por fim as que não têm sugestão.
    std::stable_sort(words.begin(), words.end(), [](const Speller::Misspelling& a, const Speller::Misspelling& b) {
        auto rank = [](const Speller::Misspelling& m) { return m.suggestion.empty() ? 2 : m.storyWord ? 1 : 0; };
        return rank(a) < rank(b);
    });
    rows_.reserve(words.size());
    for (Speller::Misspelling& m : words) addRow(std::move(m));
    rowsLayout_->addStretch(1);
    refreshSummary();
}

void SpellFixDialog::addRow(Speller::Misspelling m) {
    const size_t i = rows_.size();
    rows_.push_back({std::move(m)});
    Row& r = rows_.back();

    auto* line = new QFrame;
    line->setObjectName("linhaCorrecao");
    auto* layout = new QHBoxLayout(line);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(10);

    const QString count = r.word.at.size() > 1 ? QStringLiteral("   ×%1").arg(r.word.at.size()) : QString();
    const bool fixable = !r.word.suggestion.empty();
    r.fix = new QCheckBox(fixable ? q(r.word.word) + QStringLiteral("  →  ") + q(r.word.suggestion) + count
                                  : q(r.word.word) + count);
    r.fix->setChecked(fixable && !r.word.storyWord);
    r.fix->setEnabled(fixable);
    r.note = new QLabel(!fixable ? tr("no suggestion") : r.word.storyWord ? tr("looks like a name") : QString());
    r.note->setObjectName("subtituloDialogo");
    r.note->setTextFormat(Qt::PlainText);
    r.toDictionary = new QPushButton(tr("Add to Dictionary"));
    r.toDictionary->setObjectName("link");
    r.toDictionary->setCursor(Qt::PointingHandCursor);

    layout->addWidget(r.fix);
    layout->addWidget(r.note);
    layout->addStretch(1);
    layout->addWidget(r.toDictionary);
    rowsLayout_->addWidget(line);

    connect(r.fix, &QCheckBox::toggled, this, &SpellFixDialog::refreshSummary);
    connect(r.toDictionary, &QPushButton::clicked, this, [this, i] { setInDictionary(rows_[i], !rows_[i].inDictionary); });
}

void SpellFixDialog::setInDictionary(Row& r, bool on) {
    r.inDictionary = on;
    const bool fixable = !r.word.suggestion.empty();
    r.fix->setEnabled(fixable && !on);
    if (on) r.fix->setChecked(false);
    r.note->setText(on ? tr("goes to the Script Dictionary")
                       : !fixable ? tr("no suggestion") : r.word.storyWord ? tr("looks like a name") : QString());
    r.toDictionary->setText(on ? tr("Undo") : tr("Add to Dictionary"));
    refreshSummary();
}

void SpellFixDialog::refreshSummary() {
    int fixed = 0, kept = 0;
    for (const Row& r : rows_) {
        if (r.fix->isChecked()) fixed += static_cast<int>(r.word.at.size());
        kept += r.inDictionary;
    }
    heading_->setText(rows_.empty() ? tr("No spelling mistakes found.")
                                    : tr("%n misspelled word(s)", "", static_cast<int>(rows_.size())));
    apply_->setText(fixed ? tr("Correct %n Word(s)", "", fixed)
                          : kept ? tr("Add to Dictionary") : tr("Correct"));
    apply_->setEnabled(fixed || kept);
}

std::vector<Editor::TextFix> SpellFixDialog::fixes() const {
    std::vector<Editor::TextFix> out;
    for (const Row& r : rows_)
        if (r.fix->isChecked()) out.insert(out.end(), r.word.at.begin(), r.word.at.end());
    return out;
}

std::vector<std::u32string> SpellFixDialog::dictionaryWords() const {
    std::vector<std::u32string> out;
    for (const Row& r : rows_)
        if (r.inDictionary) out.push_back(r.word.word);
    return out;
}
