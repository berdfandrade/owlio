#pragma once
#include <QFrame>

class QLabel;
class QProgressBar;
class QPushButton;
class QToolButton;
class Updater;

// Faixa no topo da janela que acompanha o Updater: "Owlio 1.2 está disponível · Atualizar", a barra
// de download (o roteiro continua editável enquanto isso), "Pronta · Reiniciar agora" e os erros.
// Fica escondida quando não há nada a dizer.
class UpdateBar : public QFrame {
    Q_OBJECT
public:
    explicit UpdateBar(Updater& updater, QWidget* parent = nullptr);

signals:
    void restartRequested();  // instalar agora: quem ouve salva o roteiro e fecha o Owlio

private:
    void refresh();

    Updater& updater_;
    QLabel* text_;
    QProgressBar* progress_;
    QPushButton* primary_;
    QPushButton* secondary_;
    QToolButton* close_;
    bool dismissed_ = false;  // fechada pelo "×": volta só quando o estado mudar de fase
};
