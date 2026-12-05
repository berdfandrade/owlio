#pragma once
#include <QDialog>
#include <string>
#include <vector>

#include "editor.h"
#include "speller.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QVBoxLayout;

// Confirmação da correção ortográfica em lote. Uma linha por palavra errada: a caixa marcada troca
// todas as ocorrências pela sugestão, e "Adicionar ao dicionário" guarda a palavra no dicionário do
// roteiro (nomes, lugares, gírias), que nunca é corrigido. Palavras que parecem da história (em
// maiúsculas ou com inicial maiúscula no meio da frase) começam desmarcadas. O dicionário (português
// ou inglês) troca ali mesmo. Nada muda no roteiro até o usuário confirmar.
class SpellFixDialog : public QDialog {
    Q_OBJECT
public:
    explicit SpellFixDialog(Speller& speller, QWidget* parent = nullptr);

    std::vector<Editor::TextFix> fixes() const;           // das linhas marcadas
    std::vector<std::u32string> dictionaryWords() const;  // as que vão para o dicionário do roteiro
    bool hasWork() const { return !rows_.empty(); }       // havia alguma palavra errada

private:
    struct Row {
        Speller::Misspelling word;
        QCheckBox* fix = nullptr;
        QLabel* note = nullptr;
        QPushButton* toDictionary = nullptr;
        bool inDictionary = false;
    };
    void reload();
    void addRow(Speller::Misspelling m);
    void setInDictionary(Row& r, bool on);
    void refreshSummary();

    Speller& speller_;
    QComboBox* language_ = nullptr;
    QLabel* heading_ = nullptr;
    QVBoxLayout* rowsLayout_ = nullptr;
    QPushButton* apply_ = nullptr;
    std::vector<Row> rows_;
};
