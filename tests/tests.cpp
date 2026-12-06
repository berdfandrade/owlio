// Core tests (no Qt). Run: ./build/owlio_tests
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "editor.h"
#include "fdx.h"
#include "fountain.h"
#include "layout.h"
#include "spell.h"

static int failures = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            std::printf("FAILED %s:%d  %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                   \
        }                                                                 \
    } while (0)

static const char* kSample =
    "Title: O Teste\n"
    "Author: Alguém\n"
    "\n"
    "INT. CASA DE JOÃO - NOITE\n"
    "\n"
    "João entra na sala, cansado.\n"
    "\n"
    "JOÃO\n"
    "(baixinho)\n"
    "Tem alguém aí?\n"
    "\n"
    "MARIA (O.S.)\n"
    "Aqui na cozinha!\n"
    "\n"
    "CORTA PARA:\n"
    "\n"
    "EXT. RUA - DIA\n";

static void testFountain() {
    Document d = parseFountain(kSample);
    CHECK(d.titleValue("Title") == "O Teste");
    CHECK(d.titleValue("Author") == "Alguém");
    CHECK(d.paragraphs.size() == 9);
    CHECK(d.paragraphs[0].type == Element::SceneHeading);
    CHECK(d.paragraphs[1].type == Element::Action);
    CHECK(d.paragraphs[2].type == Element::Character);
    CHECK(d.paragraphs[3].type == Element::Parenthetical);
    CHECK(d.paragraphs[4].type == Element::Dialogue);
    CHECK(d.paragraphs[5].type == Element::Character);
    CHECK(d.paragraphs[6].type == Element::Dialogue);
    CHECK(d.paragraphs[7].type == Element::Transition);
    CHECK(d.paragraphs[8].type == Element::SceneHeading);

    // Ida e volta preserva tudo.
    Document d2 = parseFountain(writeFountain(d));
    CHECK(d2.paragraphs.size() == d.paragraphs.size());
    for (size_t i = 0; i < d.paragraphs.size() && i < d2.paragraphs.size(); ++i) {
        CHECK(d2.paragraphs[i].type == d.paragraphs[i].type);
        CHECK(toUpper(d2.paragraphs[i].text) == toUpper(d.paragraphs[i].text));
    }

    // Roteiro sem página de rosto começando com FADE IN: não perde a primeira linha.
    Document noTitle = parseFountain("FADE IN:\n\nINT. CASA - DIA\n");
    CHECK(noTitle.titlePage.empty());
    CHECK(noTitle.paragraphs.size() == 2);
    CHECK(noTitle.paragraphs[0].text == U"FADE IN:");

    // Elementos "forçados" sobrevivem.
    Document f;
    f.paragraphs = {{Element::SceneHeading, U"flashback"},
                    {Element::Action, U"INT. ISSO É AÇÃO"},
                    {Element::Transition, U"fade out"},
                    {Element::Character, U"McGregor"},
                    {Element::Dialogue, U"Oi."}};
    Document f2 = parseFountain(writeFountain(f));
    CHECK(f2.paragraphs.size() == 5);
    for (size_t i = 0; i < 5 && i < f2.paragraphs.size(); ++i)
        CHECK(f2.paragraphs[i].type == f.paragraphs[i].type);
}

static void testFdx() {
    Document d = parseFountain(kSample);
    Document d2 = parseFdx(writeFdx(d));
    CHECK(d2.paragraphs.size() == d.paragraphs.size());
    for (size_t i = 0; i < d.paragraphs.size() && i < d2.paragraphs.size(); ++i) {
        CHECK(d2.paragraphs[i].type == d.paragraphs[i].type);
        CHECK(d2.paragraphs[i].text == d.paragraphs[i].text);
    }
    CHECK(d2.titleValue("Title") == "O Teste");
}

static void testWrapAndLayout() {
    auto starts = wrapText(U"aaa bbb ccc", 7);
    CHECK(starts.size() == 2 && starts[1] == 8);
    CHECK(wrapText(U"curto", 60).size() == 1);

    // Diálogo longo cruzando a página gera (MORE) e (CONT'D); em português, (MAIS) e (CONT.).
    Document d;
    for (int i = 0; i < 25; ++i) d.paragraphs.push_back({Element::Action, U"Uma linha de ação."});
    d.paragraphs.push_back({Element::Character, U"JOÃO"});
    std::u32string longLine;
    for (int i = 0; i < 60; ++i) longLine += U"palavra ";
    d.paragraphs.push_back({Element::Dialogue, longLine});
    Layout L = computeLayout(d);
    CHECK(L.pageCount == 2);
    bool hasMore = false, hasContd = false;
    for (size_t i = 0; i < L.lines.size(); ++i) {
        if (L.lines[i].para < 0 && L.lines[i].virtText == U"(MORE)") hasMore = true;
        if (L.lines[i].para < 0 && L.lines[i].virtText == U"JOÃO (CONT'D)") hasContd = true;
    }
    CHECK(hasMore);
    CHECK(hasContd);
    LayoutOptions pt;
    pt.moreText = U"(MAIS)";
    pt.contdText = U"(CONT.)";
    Layout Lpt = computeLayout(d, pt);
    bool ptMore = false, ptContd = false;
    for (const auto& l : Lpt.lines) {
        if (l.para < 0 && l.virtText == U"(MAIS)") ptMore = true;
        if (l.para < 0 && l.virtText == U"JOÃO (CONT.)") ptContd = true;
    }
    CHECK(ptMore && ptContd);
    for (const auto& l : L.lines) CHECK(l.row >= 0 && l.row < page::kLinesPerPage);
    // Personagem nunca fica sozinho no fim da página.
    for (size_t i = 0; i + 1 < L.lines.size(); ++i)
        if (L.lines[i].para >= 0 && d.paragraphs[L.lines[i].para].type == Element::Character)
            CHECK(L.lines[i + 1].page == L.lines[i].page);
}

static void testEditor() {
    Editor e;
    // Documento novo começa em Cabeçalho de cena.
    CHECK(e.currentElement() == Element::SceneHeading);
    e.insertText(U"int. casa - dia");
    e.enter();
    CHECK(e.currentElement() == Element::Action);
    e.insertText(U"Ele senta.");
    e.enter();
    e.tab(false);  // Ação vazia + Tab -> Personagem
    CHECK(e.currentElement() == Element::Character);
    e.insertText(U"joão");
    e.enter();
    CHECK(e.currentElement() == Element::Dialogue);
    e.tab(false);  // Diálogo vazio + Tab -> Parentético com ()
    CHECK(e.currentElement() == Element::Parenthetical);
    CHECK(e.doc().paragraphs[e.cursor().para].text == U"()");
    e.insertText(U"sorrindo");
    e.insertText(U")");  // pula o ")" existente
    CHECK(e.doc().paragraphs[e.cursor().para].text == U"(sorrindo)");
    e.enter();
    CHECK(e.currentElement() == Element::Dialogue);
    e.insertText(U"Olá!");
    e.enter();
    CHECK(e.currentElement() == Element::Character);
    e.insertText(U"j");
    CHECK(e.suggestion() == U"OÃO");  // autocompletar
    e.enter();
    CHECK(e.doc().paragraphs[e.cursor().para - 1].text == U"jOÃO");
    CHECK(e.currentElement() == Element::Dialogue);

    // Desfazer / refazer.
    size_t n = e.doc().paragraphs.size();
    e.insertText(U"abc");
    e.undo();
    CHECK(e.doc().paragraphs[e.cursor().para].text.empty());
    e.redo();
    CHECK(e.doc().paragraphs[e.cursor().para].text == U"abc");
    CHECK(e.doc().paragraphs.size() == n);

    // Backspace no início junta parágrafos.
    e.setCursor({1, 0});
    e.backspace(false);
    CHECK(e.doc().paragraphs[0].text == U"int. casa - diaEle senta.");
    e.undo();
    CHECK(e.doc().paragraphs[1].text == U"Ele senta.");

    // Localizar / substituir.
    e.setCursor({0, 0});
    CHECK(e.find(U"SENTA"));
    CHECK(e.cursor().para == 1);
    CHECK(e.replaceAll(U"senta", U"levanta") == 1);
    CHECK(e.doc().paragraphs[1].text == U"Ele levanta.");

    // Copiar várias linhas e colar mantém os elementos.
    e.selectAll();
    std::string copied = e.copySelection();
    Editor e2;
    e2.paste(copied);
    CHECK(e2.doc().paragraphs.size() == e.doc().paragraphs.size());
    for (size_t i = 0; i < e2.doc().paragraphs.size() && i < e.doc().paragraphs.size(); ++i)
        CHECK(e2.doc().paragraphs[i].type == e.doc().paragraphs[i].type);

    // Cabeçalho autocompleta horário, conforme o idioma do roteiro.
    Editor e3;
    e3.insertText(U"INT. QUARTO - N");
    CHECK(e3.suggestion() == U"IGHT");
    e3.setScriptLanguage(ScriptLanguage::Portuguese);
    CHECK(e3.suggestion() == U"OITE");
    CHECK(e3.layoutOptions().moreText == U"(MAIS)");
}

static void testCharacters() {
    Document d;
    d.paragraphs = {{Element::SceneHeading, U"INT. A - DIA"},
                    {Element::Character, U"ANA"},
                    {Element::Dialogue, U"Oi, tudo bem?"},
                    {Element::Character, U"BETO"},
                    {Element::Dialogue, U"Tudo."},
                    {Element::SceneHeading, U"EXT. B - NOITE"},
                    {Element::Character, U"ANA (V.O.)"},
                    {Element::Parenthetical, U"(rindo)"},
                    {Element::Dialogue, U"Mentira."}};
    Editor e;
    e.setDocument(d);

    CharacterStats st = e.characterStats(U"ANA");
    CHECK(st.speeches == 2);
    CHECK(st.words == 4);
    CHECK(st.scenes == std::vector<int>({0, 1}));
    CHECK(st.firstPara == 1);
    CHECK(e.characterStats(U"BETO").scenes == std::vector<int>({0}));

    // Ficha completa, com quebras de linha e "*/" que não podem fechar o comentário do Fountain.
    CharacterInfo info;
    info.name = U"ANA";
    info.age = U"34";
    info.occupation = U"Detetive";
    info.role = U"Protagonist";
    info.traits = U"Teimosa.\nUsa óculos */ redondos.";
    info.synopsis = U"Volta à cidade natal\npara resolver um caso \\ antigo.";
    info.photo = "aGVsbG8=";
    CHECK(e.setCharacter(U"ANA", info) == 0);
    const std::string text = writeFountain(e.doc());
    Document back = parseFountain(text);
    CHECK(back.paragraphs.size() == e.doc().paragraphs.size());
    const CharacterInfo* c = back.character(U"ANA");
    CHECK(c != nullptr);
    if (c) {
        CHECK(c->age == info.age && c->occupation == info.occupation && c->role == info.role);
        CHECK(c->traits == info.traits);
        CHECK(c->synopsis == info.synopsis);
        CHECK(c->photo == info.photo);
    }

    // Renomear troca as deixas, mantém a extensão e leva a ficha junto, num só desfazer.
    info.name = U"Ana Lúcia";
    CHECK(e.setCharacter(U"ANA", info) == 2);
    CHECK(e.doc().paragraphs[1].text == U"ANA LÚCIA");
    CHECK(e.doc().paragraphs[6].text == U"ANA LÚCIA (V.O.)");
    CHECK(e.doc().character(U"ANA") == nullptr);
    CHECK(e.doc().character(U"ANA LÚCIA") && e.doc().character(U"ANA LÚCIA")->age == U"34");
    e.undo();
    CHECK(e.doc().paragraphs[6].text == U"ANA (V.O.)");
    CHECK(e.doc().character(U"ANA") && e.doc().character(U"ANA")->photo == "aGVsbG8=");

    // Ficha em branco some do arquivo.
    CHECK(e.setCharacter(U"ANA", CharacterInfo{U"ANA", {}, {}, {}, {}, {}, {}}) == 0);
    CHECK(e.doc().cast.empty());
    CHECK(writeFountain(e.doc()).find("owlio-characters") == std::string::npos);

    // Arquivos antigos, com o bloco só de fotos, continuam abrindo.
    Document old = parseFountain("INT. A - DIA\n\nANA\nOi.\n\n/* owlio-avatars\nANA: aGVsbG8=\n*/\n");
    CHECK(old.avatar(U"ANA") == "aGVsbG8=");
    CHECK(old.paragraphs.size() == 3);
}

static void testScenes() {
    Document d;
    d.paragraphs = {{Element::Transition, U"FADE IN:"},
                    {Element::SceneHeading, U"INT. A - DIA", U"Primeira cena."},
                    {Element::Action, U"Ação A."},
                    {Element::Character, U"ANA"},
                    {Element::Dialogue, U"Oi."},
                    {Element::SceneHeading, U"EXT. B - NOITE"},
                    {Element::Action, U"Ação B."},
                    {Element::SceneHeading, U"INT. C - DIA"},
                    {Element::Character, U"BRUNO (V.O.)"},
                    {Element::Dialogue, U"Tchau."}};

    // Sinopse sobrevive ao Fountain e ao FDX.
    Document f = parseFountain(writeFountain(d));
    CHECK(f.paragraphs.size() == d.paragraphs.size());
    CHECK(f.paragraphs[1].synopsis == U"Primeira cena.");
    CHECK(f.paragraphs[5].synopsis.empty());
    Document x = parseFdx(writeFdx(d));
    CHECK(x.paragraphs.size() == d.paragraphs.size());
    CHECK(x.paragraphs[1].synopsis == U"Primeira cena.");
    CHECK(x.paragraphs[1].text == U"INT. A - DIA");

    Editor e;
    e.setDocument(d);
    auto sc = e.sceneSummaries();
    CHECK(sc.size() == 3);
    CHECK(sc[0].synopsis == U"Primeira cena.");
    CHECK(sc[0].cast.size() == 1 && sc[0].cast[0] == U"ANA");
    CHECK(sc[1].preview == U"Ação B.");
    CHECK(sc[2].cast.size() == 1 && sc[2].cast[0] == U"BRUNO");
    for (auto& s : sc) CHECK(s.eighths >= 1);

    // Mover a cena C para o início (antes da A); o prólogo FADE IN: fica onde está.
    CHECK(e.moveScene(2, 0) == 0);
    auto order = e.sceneSummaries();
    CHECK(order[0].heading == U"INT. C - DIA");
    CHECK(order[1].heading == U"INT. A - DIA");
    CHECK(order[2].heading == U"EXT. B - NOITE");
    CHECK(e.doc().paragraphs[0].text == U"FADE IN:");
    CHECK(e.doc().paragraphs.size() == d.paragraphs.size());
    CHECK(e.cursor().para == 1);

    // Mover A para o fim.
    CHECK(e.moveScene(1, 3) == 2);
    CHECK(e.sceneSummaries()[2].heading == U"INT. A - DIA");
    CHECK(e.doc().paragraphs.back().text == U"Oi.");

    // Movimentos sem efeito não mexem no documento.
    int rev = e.revision();
    CHECK(e.moveScene(0, 0) == 0);
    CHECK(e.moveScene(0, 1) == 0);
    CHECK(e.revision() == rev);

    // Desfazer volta a ordem original.
    e.undo();
    e.undo();
    auto back = e.sceneSummaries();
    CHECK(back[0].heading == U"INT. A - DIA" && back[2].heading == U"INT. C - DIA");

    // Fotos dos personagens: Fountain de ida e volta e desfazer.
    e.setAvatar(U"ANA", "aGVsbG8=");
    CHECK(e.doc().avatar(U"ANA") == "aGVsbG8=");
    Document withAvatar = parseFountain(writeFountain(e.doc()));
    CHECK(withAvatar.avatar(U"ANA") == "aGVsbG8=");
    CHECK(withAvatar.paragraphs.size() == e.doc().paragraphs.size());
    e.undo();
    CHECK(e.doc().avatar(U"ANA").empty());

    e.setSynopsis(sc[1].para, U"Linha 1\nLinha 2");
    CHECK(e.doc().paragraphs[sc[1].para].synopsis == U"Linha 1 Linha 2");
    e.undo();
    CHECK(e.doc().paragraphs[sc[1].para].synopsis.empty());
}

static void testDualDialogue() {
    Document d;
    d.paragraphs = {{Element::SceneHeading, U"INT. BAR - NOITE"},
                    {Element::Character, U"ANA"},
                    {Element::Dialogue, U"Você de novo?"},
                    {Element::Character, U"BETO"},
                    {Element::Parenthetical, U"(ao mesmo tempo)"},
                    {Element::Dialogue, U"Eu de novo. Mas desta vez trouxe o dinheiro, juro."},
                    {Element::Action, U"Os dois riem."}};
    Editor e;
    e.setDocument(d);
    CHECK(!e.isDualDialogue());

    // Cursor na segunda fala: liga o diálogo duplo.
    e.setCursor({5, 0});
    CHECK(e.toggleDualDialogue());
    CHECK(e.doc().paragraphs[3].dual);
    CHECK(e.isDualDialogue());
    CHECK(dualSides(e.doc()) == std::vector<int>({0, 1, 1, 2, 2, 2, 0}));

    // Leiaute: as duas falas começam na mesma linha, em colunas diferentes.
    const Layout& L = e.layout();
    const LayoutLine& ana = L.lines[L.paraLines[1].front()];
    const LayoutLine& beto = L.lines[L.paraLines[3].front()];
    CHECK(ana.row == beto.row && ana.page == beto.page);
    CHECK(ana.col < 40 && beto.col > 45);
    for (int li : L.paraLines[5]) CHECK(L.lines[li].col == 46 && L.lines[li].row > beto.row);
    for (int li : L.paraLines[2]) CHECK(L.lines[li].col == 15);
    // A ação seguinte vem depois da coluna mais longa (a da direita), com uma linha em branco.
    int lowest = 0;
    for (int k = 1; k <= 5; ++k)
        for (int li : L.paraLines[k]) lowest = std::max(lowest, L.lines[li].row);
    CHECK(L.lines[L.paraLines[6].front()].row == lowest + 2);

    // Fountain e FDX de ida e volta.
    const std::string fountain = writeFountain(e.doc());
    CHECK(fountain.find("BETO ^") != std::string::npos);
    Document f = parseFountain(fountain);
    CHECK(f.paragraphs.size() == 7 && f.paragraphs[3].dual && !f.paragraphs[1].dual);
    const std::string fdx = writeFdx(e.doc());
    CHECK(fdx.find("<DualDialogue>") != std::string::npos);
    Document x = parseFdx(fdx);
    CHECK(x.paragraphs.size() == 7);
    if (x.paragraphs.size() == 7) {
        CHECK(x.paragraphs[3].type == Element::Character && x.paragraphs[3].dual);
        CHECK(x.paragraphs[1].type == Element::Character && !x.paragraphs[1].dual);
        CHECK(x.paragraphs[5].text == d.paragraphs[5].text);
        CHECK(x.paragraphs[6].type == Element::Action);
    }

    // Na fala da esquerda, desliga o par; desfazer volta.
    e.setCursor({2, 0});
    CHECK(e.toggleDualDialogue());
    CHECK(!e.doc().paragraphs[3].dual && !e.isDualDialogue());
    e.undo();
    CHECK(e.doc().paragraphs[3].dual);
    e.undo();
    CHECK(!e.doc().paragraphs[3].dual);

    // Na primeira fala, liga com a seguinte.
    e.setCursor({1, 0});
    CHECK(e.toggleDualDialogue());
    CHECK(e.doc().paragraphs[3].dual);

    // Fora de uma fala, ou sem fala vizinha, não faz nada.
    e.setCursor({6, 0});
    CHECK(!e.toggleDualDialogue());
    Editor solo;
    Document s1;
    s1.paragraphs = {{Element::Character, U"ANA"}, {Element::Dialogue, U"Oi."}, {Element::Action, U"Fim."}};
    solo.setDocument(s1);
    solo.setCursor({1, 0});
    CHECK(!solo.toggleDualDialogue());

    // "^" num arquivo sem fala anterior é ignorado no leiaute.
    Document lone = parseFountain("INT. A - DIA\n\nANA ^\nOi.\n");
    CHECK(lone.paragraphs.size() == 3 && lone.paragraphs[1].dual);
    CHECK(dualSides(lone) == std::vector<int>({0, 0, 0}));
}

static void testBeatBoard() {
    Editor e;
    Document d;
    d.paragraphs = {{Element::SceneHeading, U"INT. A - DIA"}, {Element::Action, U"Algo."}};
    e.setDocument(d);

    Beat a;
    a.x = 10; a.y = 20; a.w = 240; a.h = 160;
    a.title = U"Abertura";
    a.text = U"Helena chega atrasada.\nChove */ muito.";
    a.color = "#6e7bf2";
    a.image = std::make_shared<const std::string>("aGVsbG8=");
    const int ia = e.addBeat(a);
    Beat b;
    b.x = 400.5; b.y = -30;
    b.title = U"Virada";
    const int ib = e.addBeat(b);
    CHECK(ia == 1 && ib == 2);
    CHECK(e.addFlow(ia, ib));
    CHECK(!e.addFlow(ia, ib));   // repetida
    CHECK(!e.addFlow(ib, ia));   // invertida
    CHECK(!e.addFlow(ia, ia));   // para si mesma
    CHECK(!e.addFlow(ia, 99));   // beat que não existe

    // Fountain de ida e volta; o roteiro não muda.
    const std::string text = writeFountain(e.doc());
    CHECK(text.find("owlio-beatboard") != std::string::npos);
    Document back = parseFountain(text);
    CHECK(back.paragraphs.size() == 2);
    CHECK(back.board.beats.size() == 2 && back.board.flows.size() == 1);
    if (const Beat* r = back.board.beat(ia)) {
        CHECK(r->x == 10 && r->y == 20 && r->w == 240 && r->h == 160);
        CHECK(r->title == a.title && r->text == a.text && r->color == a.color);
        CHECK(r->image && *r->image == "aGVsbG8=");
    } else {
        CHECK(false);
    }
    if (const Beat* r = back.board.beat(ib)) CHECK(r->x == 400.5 && r->y == -30 && !r->image);
    CHECK(back.board.flows[0] == (FlowLine{ia, ib}));

    // Mover é um passo de desfazer; mover para o mesmo lugar não cria passo.
    Beat moved = *e.doc().board.beat(ib);
    moved.x += 50;
    e.updateBeats({moved});
    CHECK(e.doc().board.beat(ib)->x == 450.5);
    const int rev = e.revision();
    e.updateBeats({moved});
    CHECK(e.revision() == rev);
    e.undo();
    CHECK(e.doc().board.beat(ib)->x == 400.5);

    // Apagar um beat leva junto a linha; desfazer volta os dois.
    e.removeBeats({ia});
    CHECK(e.doc().board.beats.size() == 1 && e.doc().board.flows.empty());
    e.undo();
    CHECK(e.doc().board.beats.size() == 2 && e.doc().board.flows.size() == 1);
    e.removeFlows({FlowLine{ia, ib}});
    CHECK(e.doc().board.flows.empty());

    // Copiar e colar texto do roteiro não leva o quadro junto.
    e.selectAll();
    CHECK(e.copySelection().find("owlio-beatboard") == std::string::npos);

    // Quadro vazio não escreve bloco; linhas inválidas e ids repetidos são corrigidos ao ler.
    Editor empty;
    CHECK(writeFountain(empty.doc()).find("owlio-beatboard") == std::string::npos);
    Document odd = parseFountain(
        "INT. A - DIA\n\n/* owlio-beatboard\nbeat: 3\nframe: 0 0 10 10\nbeat: 3\ntitle: B\nflow: 3 9\n*/\n");
    CHECK(odd.board.beats.size() == 2 && odd.board.beats[0].id != odd.board.beats[1].id);
    CHECK(odd.board.beats[0].w >= 80 && odd.board.flows.empty());
}

static void testRelations() {
    Editor e;
    Document d;
    d.paragraphs = {{Element::SceneHeading, U"INT. A - DIA"}, {Element::Character, U"HELENA"},
                    {Element::Dialogue, U"Oi."},          {Element::Character, U"RUI (V.O.)"},
                    {Element::Dialogue, U"Oi, mana."}};
    e.setDocument(d);
    RelationMap m;
    m.nodes = {{U"HELENA", 10.5, -20}, {U"RUI", 300, 40}};
    m.links = {{U"HELENA", U"RUI", RelationKind::Family, U"irmãos */ gêmeos"}};
    e.setRelations(m);
    CHECK(e.canUndo());
    const Document back = parseFountain(writeFountain(e.doc()));
    CHECK(back.paragraphs.size() == d.paragraphs.size());
    CHECK(back.relations.nodes.size() == 2 && back.relations.links.size() == 1);
    if (const CharacterNode* n = back.relations.node(U"HELENA")) CHECK(n->x == 10.5 && n->y == -20);
    if (const Relationship* r = back.relations.link(U"RUI", U"HELENA"))
        CHECK(r->kind == RelationKind::Family && r->label == U"irmãos */ gêmeos");
    else CHECK(false);

    // Renomear leva junto o lugar no mapa e as ligações.
    CharacterInfo rui;
    rui.name = U"RAUL";
    CHECK(e.setCharacter(U"RUI", rui) == 1);
    CHECK(e.doc().paragraphs[3].text == U"RAUL (V.O.)");
    CHECK(e.doc().relations.node(U"RAUL") && !e.doc().relations.node(U"RUI"));
    CHECK(e.doc().relations.link(U"HELENA", U"RAUL") != nullptr);
    e.undo();
    CHECK(e.doc().relations.node(U"RUI") && e.doc().paragraphs[3].text == U"RUI (V.O.)");
    e.undo();
    CHECK(e.doc().relations.empty());

    // Ligações estranhas no arquivo são descartadas.
    const Document odd = parseFountain(
        "INT. A - DIA\n\n/* owlio-relations\nnode: 1 2 ANA\nnode: x y BIA\nlink: ANA\nwith: ANA\n"
        "link: ANA\nwith: BIA\nkind: love\nlink: BIA\nwith: ANA\n*/\n");
    CHECK(odd.relations.nodes.size() == 1 && odd.relations.links.size() == 1);
    CHECK(odd.relations.links[0].kind == RelationKind::Love);
    CHECK(odd.paragraphs.size() == 1);
}

static void testStructure() {
    Editor e;
    Document d;
    d.paragraphs = {{Element::SceneHeading, U"INT. A - DIA"}};
    e.setDocument(d);
    CHECK(writeFountain(e.doc()).find("owlio-structure") == std::string::npos);  // padrão não vai para o arquivo
    StoryStructure st;
    st.preset = "episode";
    st.acts = {{U"Teaser", U"", 0.1, "#3f8fe0"}, {U"Ato */ um", U"Gancho", 0.6, "#8a6fd6"}, {U"Tag", U"", 1.0, "#e0567a"}};
    st.beats = {{U"Act out", 0.6}};
    e.setStructure(st);
    const Document back = parseFountain(writeFountain(e.doc()));
    CHECK(back.structure == st);
    CHECK(back.paragraphs.size() == 1);
    e.undo();
    CHECK(e.doc().structure.empty());
    const Document odd = parseFountain("INT. A\n\n/* owlio-structure\nact: A\nend: 0.7\nact: B\nend: 0.2\nbeat: 3 X\n*/\n");
    CHECK(odd.structure.acts.size() == 2 && odd.structure.acts[1].end == 1.0 && odd.structure.acts[0].end == 0.7);
    CHECK(odd.structure.beats.size() == 1 && odd.structure.beats[0].at == 1.0);
}

static void testRestoreContent() {
    Editor e;
    e.setDocument(parseFountain("Title: Nova\n\nINT. CASA - DIA\n\nAna entra.\n\nINT. RUA - NOITE\n\nChove.\n"));
    const Document old = parseFountain("Title: Velha\n\nINT. CASA - DIA\n\nAna sai.\n");
    e.restoreContent(old);
    CHECK(e.doc().paragraphs.size() == 2 && e.doc().paragraphs[1].text == U"Ana sai.");
    CHECK(e.doc().titleValue("Title") == "Velha");
    CHECK(e.modified() && e.canUndo());
    e.undo();
    CHECK(e.doc().paragraphs.size() == 4 && e.doc().titleValue("Title") == "Nova");
    e.redo();
    CHECK(e.doc().paragraphs[1].text == U"Ana sai.");
}

static void testSpelling() {
    SpellChecker sp;
    CHECK(!sp.loaded());
    const std::string aff = "\xEF\xBB\xBFSET UTF-8\nFLAG UTF-8\nPFX R Y 1\nPFX R 0 re .\nSFX S Y 2\nSFX S 0 s [^s]\n"
                            "SFX S 0 es s\nSFX A Y 1\nSFX A o a [^ã]o\n";
    CHECK(sp.load(aff, "\xEF\xBB\xBF" "5\ncasa/S\nfazer/RS\nmenino/AS\nBrasil\npaís/S\n"));
    auto ok = [&](const char* w) { return sp.check(utf8ToU32(w)); };
    CHECK(ok("casa") && ok("casas") && ok("Casa") && ok("CASAS"));
    CHECK(ok("refazer") && ok("refazers"));                   // prefixo, e prefixo com sufixo
    CHECK(ok("menina") && ok("meninos") && ok("países"));     // troca de final e condição
    CHECK(!ok("paíss") && !ok("caza") && !ok("recasa") && !ok("casaes"));
    CHECK(ok("Brasil") && ok("BRASIL") && !ok("brasil"));     // nome próprio só com maiúscula
    CHECK(ok("casa-menino") && !ok("casa-caza") && ok("d'casa") && ok("a"));

    const std::u32string text = utf8ToU32("Ana disse: guarda-chuva, d’água 2ª vez — fim!");
    std::vector<std::string> words;
    for (const WordSpan& w : wordSpans(text)) words.push_back(u32ToUtf8(text.substr(w.start, w.len)));
    CHECK((words == std::vector<std::string>{"Ana", "disse", "guarda-chuva", "d’água", "vez", "fim"}));

    // O dicionário do roteiro vai e volta no arquivo e entra no desfazer.
    Editor e;
    e.setDocument(parseFountain("INT. CASA - DIA\n\nAna entra.\n"));
    e.addCustomWord(utf8ToU32("Odeon"));
    e.addCustomWord(utf8ToU32("odeon"));  // repetida
    e.addCustomWord(utf8ToU32("xodó */ fim"));
    CHECK(e.doc().dictionary.size() == 2 && e.isCustomWord(utf8ToU32("ODEON")) && !e.isCustomWord(utf8ToU32("Ana")));
    const Document back = parseFountain(writeFountain(e.doc()));
    CHECK(back.dictionary == e.doc().dictionary);
    CHECK(back.paragraphs.size() == e.doc().paragraphs.size());
    e.undo();
    CHECK(e.doc().dictionary.size() == 1);

    // Sugestões: acento, letras fora de ordem, letra a mais; com as maiúsculas da palavra.
    SpellChecker sg;
    CHECK(sg.load("SET UTF-8\nTRY aeiouscnrtlpm\n", "5\nnão\nwalks\nsmiles\ncasa\ncaso\n"));
    auto first = [&](const char* w) {
        const auto s = sg.suggest(utf8ToU32(w));
        return s.empty() ? std::string() : u32ToUtf8(s.front());
    };
    CHECK(first("nao") == "não" && first("wakls") == "walks" && first("smilse") == "smiles");
    CHECK(first("Cassa") == "Casa" && first("NAO") == "NÃO" && first("xyzw").empty());

    // Correção em lote: um passo de desfazer, e trechos que mudaram desde a busca são pulados.
    Editor fx;
    fx.setDocument(parseFountain("INT. CASA - DIA\n\nAna wakls e smilse.\n"));
    const int before = fx.revision();
    CHECK(fx.applyFixes({{1, 4, 5, U"wakls", U"walks"}, {1, 12, 6, U"smilse", U"smiles"}, {1, 0, 3, U"Bia", U"Ana"}}) == 2);
    CHECK(fx.doc().paragraphs[1].text == U"Ana walks e smiles." && fx.revision() > before);
    fx.undo();
    CHECK(fx.doc().paragraphs[1].text == U"Ana wakls e smilse.");
}

// Arquivos quebrados ou maliciosos: nada trava, nada vira NaN.
static void testMalformedInput() {
    // <DualDialogue sem '>' fazia a leitura recomeçar do início para sempre.
    const Document d = parseFdx("<FinalDraft><Content><Paragraph Type=\"Action\"><DualDialogue");
    CHECK(!d.paragraphs.empty());
    // "nan" e "inf" nos blocos do roteiro viram valores sãos.
    const Document f = parseFountain("INT. CASA - DIA\n\nAna.\n\n/* owlio-structure\npreset: custom\nact: Um\nend: nan\n"
                                     "act: Dois\nend: 1\nbeat: inf Virada\n*/\n\n/* owlio-beatboard\nbeat: 1\n"
                                     "frame: 1e300 nan inf 50\ntitle: x\n*/\n");
    CHECK(!f.structure.acts.empty() && std::isfinite(f.structure.acts[0].end));
    for (const StoryBeat& b : f.structure.beats) CHECK(std::isfinite(b.at) && b.at >= 0 && b.at <= 1);
    CHECK(f.board.beats.size() == 1 && std::abs(f.board.beats[0].x) <= 1e6 && std::isfinite(f.board.beats[0].y) &&
          f.board.beats[0].w <= 10000 && f.board.beats[0].h >= 60);
    // Fora do plano básico (emoji), maiúsculas e minúsculas não truncam o caractere.
    CHECK(toUpper(char32_t(0x1F600)) == 0x1F600 && toLower(char32_t(0x1D400)) == 0x1D400);
}

// Negrito e itálico: guardados por letra, mantidos nas edições, no Fountain e no FDX.
static void testEmphasis() {
    auto styles = [](const Paragraph& p) {
        std::string out;
        for (size_t i = 0; i < p.text.size(); ++i) out += char('0' + p.styleAt(static_cast<int>(i)));
        return out;
    };

    // O parágrafo mantém texto e ênfase alinhados.
    Paragraph p{Element::Action, U"ab"};
    p.insert(1, U"XY", kBold);
    CHECK(p.text == U"aXYb" && styles(p) == "0110");
    p.erase(0, 2);
    CHECK(p.text == U"Yb" && styles(p) == "10");
    p.replace(0, 1, U"ZZZ");  // o texto novo herda a ênfase do trocado
    CHECK(p.text == U"ZZZb" && styles(p) == "1110");
    p.setStyle(0, 4, kBold, false);
    CHECK(p.style.empty() && !p.styled());

    // Editor: Ctrl+B na seleção liga; de novo, desliga; um passo de desfazer cada.
    Editor e;
    e.setDocument(parseFountain("INT. CASA - DIA\n\nAna entra devagar.\n"));
    e.setCursor({1, 4});
    e.setCursor({1, 10}, true);  // "entra "
    e.toggleStyle(kBold);
    CHECK(styles(e.doc().paragraphs[1]) == "000011111100000000");
    CHECK(e.currentStyle() == kBold);
    e.toggleStyle(kBold);
    CHECK(e.doc().paragraphs[1].style.empty());
    e.undo();
    CHECK(e.doc().paragraphs[1].styleAt(4) == kBold);

    // Sem seleção: vale para o que for digitado, e continua enquanto se digita.
    e.setCursor({1, 3});
    e.toggleStyle(kItalic);
    e.insertText(U" já");
    CHECK(e.doc().paragraphs[1].text == U"Ana já entra devagar.");
    CHECK(styles(e.doc().paragraphs[1]) == "000222011111100000000");
    // Digitar logo depois de um trecho com ênfase continua com ela; mover o cursor desfaz a escolha.
    e.insertText(U"!");
    CHECK(e.doc().paragraphs[1].styleAt(6) == kItalic);
    e.setCursor({1, 0});
    CHECK(e.currentStyle() == kPlain);

    // Enter divide o parágrafo e a ênfase vai junto; Backspace no começo junta de novo.
    e.setDocument(parseFountain("INT. CASA - DIA\n\nAna **entra** devagar.\n"));
    CHECK(e.doc().paragraphs[1].text == U"Ana entra devagar.");
    e.setCursor({1, 6});
    e.enter();
    CHECK(e.doc().paragraphs[1].text == U"Ana en" && styles(e.doc().paragraphs[2]) == "111000000000");
    e.backspace(false);
    CHECK(e.doc().paragraphs[1].text == U"Ana entra devagar." && styles(e.doc().paragraphs[1]) == "000011111000000000");
    // Colar várias linhas e corrigir ortografia não perdem a ênfase.
    e.setCursor({1, 4});
    e.setCursor({1, 9}, true);
    const std::string copied = e.copySelection();
    CHECK(copied == "entra");
    CHECK(e.applyFixes({{1, 4, 5, U"entra", U"sai"}}) == 1);
    CHECK(e.doc().paragraphs[1].text == U"Ana sai devagar." && styles(e.doc().paragraphs[1]) == "0000111000000000");

    // Fountain: *itálico*, **negrito**, ***os dois***, e de volta igual.
    const char* src = "INT. CASA - DIA\n\nAna *olha* e **grita** muito ***alto***.\n\nANA\n(*baixinho*)\nVem **cá**.\n";
    Document d = parseFountain(src);
    CHECK(d.paragraphs[1].text == U"Ana olha e grita muito alto.");
    CHECK(styles(d.paragraphs[1]) == "0000222200011111000000033330");
    CHECK(d.paragraphs[3].type == Element::Parenthetical && d.paragraphs[3].text == U"(baixinho)");
    CHECK(d.paragraphs[3].styleAt(0) == kPlain && d.paragraphs[3].styleAt(1) == kItalic);
    const Document back = parseFountain(writeFountain(d));
    CHECK(back.paragraphs.size() == d.paragraphs.size());
    for (size_t i = 0; i < d.paragraphs.size() && i < back.paragraphs.size(); ++i)
        CHECK(back.paragraphs[i].text == d.paragraphs[i].text && back.paragraphs[i].style == d.paragraphs[i].style &&
              back.paragraphs[i].type == d.paragraphs[i].type);

    // Asteriscos que não fecham são texto; um asterisco de verdade num trecho com ênfase ganha "\".
    Document lit = parseFountain("INT. CASA - DIA\n\n5 * 3 = 15, e **sem fim.\n\nUm \\* escapado.\n");
    CHECK(lit.paragraphs[1].text == U"5 * 3 = 15, e **sem fim." && lit.paragraphs[1].style.empty());
    CHECK(lit.paragraphs[2].text == U"Um * escapado.");
    CHECK(writeFountain(lit).find("5 * 3 = 15, e **sem fim.") != std::string::npos);  // sem "\" à toa
    Document star = parseFountain("INT. CASA - DIA\n\nNota.\n");
    star.paragraphs[1].setText(U"*a*");
    const Document starBack = parseFountain(writeFountain(star));
    CHECK(starBack.paragraphs[1].text == U"*a*" && starBack.paragraphs[1].style.empty());

    // Um cabeçalho de cena todo em negrito continua sendo cabeçalho depois de salvar.
    Document heading = parseFountain("INT. CASA - DIA\n\nAna.\n");
    heading.paragraphs[0].setStyle(0, 15, kBold, true);
    const Document headingBack = parseFountain(writeFountain(heading));
    CHECK(headingBack.paragraphs[0].type == Element::SceneHeading && headingBack.paragraphs[0].text == U"INT. CASA - DIA");
    CHECK(headingBack.paragraphs[0].styleAt(0) == kBold && headingBack.paragraphs[0].styleAt(14) == kBold);

    // Sublinhado: _assim_, combinável com os outros; "____" de assinatura e nome_de_arquivo ficam texto.
    Document under = parseFountain("INT. CASA - DIA\n\nUm _aviso_ e _**alerta**_.\n\nAssine: ____ ou arquivo_final.\n");
    CHECK(under.paragraphs[1].text == U"Um aviso e alerta.");
    CHECK(styles(under.paragraphs[1]) == "000444440005555550");
    CHECK(under.paragraphs[2].text == U"Assine: ____ ou arquivo_final." && under.paragraphs[2].style.empty());
    const Document underBack = parseFountain(writeFountain(under));
    CHECK(underBack.paragraphs[1].text == under.paragraphs[1].text && underBack.paragraphs[1].style == under.paragraphs[1].style);
    CHECK(underBack.paragraphs[2].text == under.paragraphs[2].text && underBack.paragraphs[2].style.empty());
    const Document underFdx = parseFdx(writeFdx(under));
    CHECK(underFdx.paragraphs[1].style == under.paragraphs[1].style);
    CHECK(writeFdx(under).find("<Text Style=\"Bold+Underline\">alerta</Text>") != std::string::npos);

    // FDX: um <Text Style="..."> por trecho, e de volta igual.
    const std::string fdx = writeFdx(d);
    CHECK(fdx.find("<Text Style=\"Italic\">olha</Text>") != std::string::npos);
    CHECK(fdx.find("<Text Style=\"Bold+Italic\">alto</Text>") != std::string::npos);
    const Document fdxBack = parseFdx(fdx);
    CHECK(fdxBack.paragraphs[1].text == d.paragraphs[1].text && fdxBack.paragraphs[1].style == d.paragraphs[1].style);
    const Document fd = parseFdx("<FinalDraft><Content><Paragraph Type=\"Action\"><Text>Ana </Text>"
                                 "<Text Style=\"Bold+Underline\">grita</Text></Paragraph></Content></FinalDraft>");
    CHECK(fd.paragraphs[0].text == U"Ana grita" && styles(fd.paragraphs[0]) == "000055555");
}

static void testPaper() {
    std::string src = "INT. CASA - DIA\n\n";
    for (int i = 0; i < 300; ++i) src += "Ana anda pela sala, olha a janela e volta para o sofá sem dizer nada.\n\n";
    Editor e;
    e.setScriptLanguage(ScriptLanguage::Portuguese);
    e.setDocument(parseFountain(src));
    const int letterPages = e.layout().pageCount;
    CHECK(e.layout().linesPerPage == 54 && e.paper().width == 8.5);
    e.setPaper(Paper::A4);
    CHECK(e.layout().linesPerPage == 58 && e.paper().height > 11.6);
    CHECK(e.layout().pageCount < letterPages);
    for (const auto& l : e.layout().lines) CHECK(l.row >= 0 && l.row < 58);
    e.setScriptLanguage(ScriptLanguage::English);  // trocar a convenção não volta para Carta
    CHECK(e.layoutOptions().paper == Paper::A4 && e.layoutOptions().moreText == U"(MORE)");
}

int main() {
    testScenes();
    testFountain();
    testFdx();
    testWrapAndLayout();
    testEditor();
    testCharacters();
    testDualDialogue();
    testBeatBoard();
    testRelations();
    testStructure();
    testRestoreContent();
    testSpelling();
    testPaper();
    testMalformedInput();
    testEmphasis();
    if (failures == 0) std::printf("All tests passed.\n");
    return failures == 0 ? 0 : 1;
}
