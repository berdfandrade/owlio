#include "fountain.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <vector>

namespace {

// Um número lido do arquivo dentro de [lo, hi]; NaN ou infinito viram `fallback`. std::atof e
// operator>> aceitam "nan" e "inf", e std::clamp(NaN, ...) devolve NaN, que quebra std::sort e o zoom.
double finiteIn(double v, double lo, double hi, double fallback) {
    return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
}

bool isLetter(char32_t c) { return toUpper(c) != toLower(c); }
bool isLowercase(char32_t c) { return isLetter(c) && toUpper(c) != c; }

bool hasLetter(const std::u32string& s) {
    for (char32_t c : s)
        if (isLetter(c)) return true;
    return false;
}

bool isAllCaps(const std::u32string& s) {
    for (char32_t c : s)
        if (isLowercase(c)) return false;
    return hasLetter(s);
}

bool endsWith(const std::u32string& s, const std::u32string& suf) {
    return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
}

bool looksLikeTransition(const std::u32string& s) {
    return isAllCaps(s) && (endsWith(s, U"TO:") || endsWith(s, U"PARA:"));
}

// Nome de personagem válido: tudo em maiúsculas antes de uma extensão "(V.O.)".
bool looksLikeCharacterCue(const std::u32string& s) {
    std::u32string name = s;
    size_t paren = name.find(U'(');
    if (paren != std::u32string::npos) name = name.substr(0, paren);
    name = trim(name);
    if (!name.empty() && name.back() == U'^') name.pop_back();  // diálogo duplo
    return !name.empty() && isAllCaps(name) && !looksLikeTransition(s);
}

// Chave de página de rosto: "Title", "Draft date"... Linhas em CAIXA ALTA como "FADE IN:"
// não contam, a não ser que sejam chaves conhecidas ("TITLE:").
bool isTitleKey(const std::u32string& key) {
    if (key.empty() || isSpace(key[0])) return false;
    for (char32_t c : key)
        if (!(isLetter(c) || c == U' ' || (c >= U'0' && c <= U'9'))) return false;
    static const char32_t* known[] = {U"TITLE", U"CREDIT", U"AUTHOR", U"AUTHORS", U"SOURCE",
                                      U"DRAFT DATE", U"DATE", U"CONTACT", U"COPYRIGHT", U"NOTES",
                                      U"REVISION", U"TÍTULO", U"AUTOR", U"AUTORES", U"CONTATO"};
    const std::u32string up = toUpper(trim(key));
    for (const char32_t* k : known)
        if (up == k) return true;
    return !isAllCaps(key);
}

std::u32string stripSceneNumber(const std::u32string& s) {
    // "INT. CASA - DIA #12#" -> "INT. CASA - DIA"
    if (s.size() > 2 && s.back() == U'#') {
        size_t open = s.rfind(U'#', s.size() - 2);
        if (open != std::u32string::npos && open > 0) return trim(s.substr(0, open));
    }
    return s;
}

std::string removeComments(const std::string& src) {
    std::string out;
    out.reserve(src.size());
    size_t i = 0;
    while (i < src.size()) {
        if (src.compare(i, 2, "/*") == 0) {
            size_t e = src.find("*/", i + 2);
            i = (e == std::string::npos) ? src.size() : e + 2;
        } else if (src.compare(i, 2, "[[") == 0) {
            size_t e = src.find("]]", i + 2);
            i = (e == std::string::npos) ? src.size() : e + 2;
        } else {
            out.push_back(src[i++]);
        }
    }
    return out;
}

}  // namespace

bool looksLikeSceneHeading(const std::u32string& line) {
    std::u32string u = toUpper(trim(line));
    static const std::u32string prefixes[] = {U"INT./EXT", U"INT/EXT", U"EXT./INT", U"EXT/INT",
                                              U"I/E", U"INT", U"EXT", U"EST"};
    for (const auto& p : prefixes) {
        if (u.size() > p.size() && u.compare(0, p.size(), p) == 0) {
            char32_t c = u[p.size()];
            if (c == U'.' || c == U' ') return true;
        }
    }
    return false;
}

namespace {
// Fichas dos personagens num comentário que outros apps Fountain ignoram.
const char* const kCastBlock = "/* owlio-characters";
const char* const kAvatarBlock = "/* owlio-avatars";  // formato antigo: só fotos
const char* const kBoardBlock = "/* owlio-beatboard";  // Beat Board: beats e linhas de fluxo
const char* const kRelationsBlock = "/* owlio-relations";  // mapa de relações entre personagens
const char* const kStructureBlock = "/* owlio-structure";  // forma narrativa da linha do tempo
const char* const kDictionaryBlock = "/* owlio-dictionary";  // palavras que o corretor aceita neste roteiro

// Valores numa linha só: \ vira \\, quebra de linha vira \n e "*/" não pode fechar o comentário.
std::string escapeValue(const std::u32string& v) {
    std::string out;
    for (char c : u32ToUtf8(v)) {
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') continue;
        else if (c == '/' && !out.empty() && out.back() == '*') out += "\\/";
        else out += c;
    }
    return out;
}

std::u32string unescapeValue(const std::string& v) {
    std::string out;
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i] == '\\' && i + 1 < v.size()) {
            const char n = v[++i];
            out += n == 'n' ? '\n' : n;
        } else {
            out += v[i];
        }
    }
    return utf8ToU32(out);
}

std::vector<std::string> blockLines(const std::string& src, const char* tag) {
    std::vector<std::string> lines;
    size_t start = src.find(tag);
    if (start == std::string::npos) return lines;
    size_t end = src.find("*/", start);
    if (end == std::string::npos) return lines;
    std::string body = src.substr(start + strlen(tag), end - start - strlen(tag));
    size_t pos = 0;
    while (pos < body.size()) {
        size_t nl = body.find('\n', pos);
        std::string line = body.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? body.size() : nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) lines.push_back(line);
    }
    return lines;
}

std::vector<CharacterInfo> readCast(const std::string& src) {
    std::vector<CharacterInfo> out;
    for (const std::string& line : blockLines(src, kCastBlock)) {
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string key = line.substr(0, colon);
        std::string raw = line.substr(colon + 1);
        if (!raw.empty() && raw[0] == ' ') raw.erase(0, 1);
        if (key == "name") {
            out.emplace_back();
            out.back().name = toUpper(trim(unescapeValue(raw)));
            continue;
        }
        if (out.empty()) continue;
        CharacterInfo& c = out.back();
        if (key == "photo") c.photo = raw;
        else if (key == "age") c.age = unescapeValue(raw);
        else if (key == "occupation") c.occupation = unescapeValue(raw);
        else if (key == "role") c.role = unescapeValue(raw);
        else if (key == "traits") c.traits = unescapeValue(raw);
        else if (key == "synopsis") c.synopsis = unescapeValue(raw);
    }
    // Arquivos antigos: "NOME: base64".
    for (const std::string& line : blockLines(src, kAvatarBlock)) {
        size_t colon = line.rfind(": ");
        if (colon == std::string::npos) continue;
        std::u32string name = trim(utf8ToU32(line.substr(0, colon)));
        if (name.empty()) continue;
        auto it = std::find_if(out.begin(), out.end(), [&](const CharacterInfo& c) { return c.name == name; });
        if (it == out.end()) {
            out.emplace_back();
            out.back().name = name;
            it = out.end() - 1;
        }
        if (it->photo.empty()) it->photo = line.substr(colon + 2);
    }
    out.erase(std::remove_if(out.begin(), out.end(),
                             [](const CharacterInfo& c) { return c.name.empty() || c.blank(); }),
              out.end());
    return out;
}
RelationMap readRelations(const std::string& src) {
    RelationMap m;
    for (const std::string& line : blockLines(src, kRelationsBlock)) {
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string key = line.substr(0, colon);
        std::string raw = line.substr(colon + 1);
        if (!raw.empty() && raw[0] == ' ') raw.erase(0, 1);
        if (key == "node") {  // node: x y NOME
            std::istringstream in(raw);
            CharacterNode n;
            if (!(in >> n.x >> n.y)) continue;
            n.x = finiteIn(n.x, -1e6, 1e6, 0);
            n.y = finiteIn(n.y, -1e6, 1e6, 0);
            std::string rest;
            std::getline(in, rest);
            n.name = toUpper(trim(unescapeValue(rest)));
            if (!n.name.empty() && !m.node(n.name)) m.nodes.push_back(n);
        } else if (key == "link") {
            m.links.emplace_back();
            m.links.back().a = toUpper(trim(unescapeValue(raw)));
        } else if (!m.links.empty()) {
            Relationship& r = m.links.back();
            if (key == "with") r.b = toUpper(trim(unescapeValue(raw)));
            else if (key == "kind") r.kind = relationKindFromKey(raw);
            else if (key == "label") r.label = unescapeValue(raw);
        }
    }
    std::vector<Relationship> kept;
    for (const Relationship& r : m.links)
        if (!r.a.empty() && !r.b.empty() && r.a != r.b && !std::any_of(kept.begin(), kept.end(), [&](const Relationship& k) {
                return k.links(r.a, r.b);
            }))
            kept.push_back(r);
    m.links = std::move(kept);
    return m;
}

std::vector<std::u32string> readDictionary(const std::string& src) {
    std::vector<std::u32string> words;
    for (const std::string& line : blockLines(src, kDictionaryBlock))
        if (line.compare(0, 6, "word: ") == 0 && line.size() > 6) words.push_back(unescapeValue(line.substr(6)));
    return words;
}

StoryStructure readStructure(const std::string& src) {
    StoryStructure st;
    for (const std::string& line : blockLines(src, kStructureBlock)) {
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string key = line.substr(0, colon);
        std::string raw = line.substr(colon + 1);
        if (!raw.empty() && raw[0] == ' ') raw.erase(0, 1);
        if (key == "preset") st.preset = raw;
        else if (key == "act") { st.acts.emplace_back(); st.acts.back().name = unescapeValue(raw); }
        else if (key == "sub" && !st.acts.empty()) st.acts.back().subtitle = unescapeValue(raw);
        else if (key == "end" && !st.acts.empty()) st.acts.back().end = finiteIn(std::atof(raw.c_str()), 0, 1, 1);
        else if (key == "color" && !st.acts.empty()) st.acts.back().color = raw;
        else if (key == "beat") {  // beat: 0.25 Nome
            std::istringstream in(raw);
            StoryBeat b;
            if (!(in >> b.at)) continue;
            std::string rest;
            std::getline(in, rest);
            b.name = trim(unescapeValue(rest));
            b.at = finiteIn(b.at, 0, 1, 0.5);
            st.beats.push_back(b);
        }
    }
    // Fins crescentes e o último em 1; sem atos, nada vale.
    double prev = 0;
    for (StoryAct& a : st.acts) {
        a.end = std::clamp(a.end, prev, 1.0);
        prev = a.end;
    }
    if (!st.acts.empty()) st.acts.back().end = 1.0;
    else st.beats.clear();
    return st;
}

BeatBoard readBoard(const std::string& src) {
    BeatBoard bb;
    for (const std::string& line : blockLines(src, kBoardBlock)) {
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string key = line.substr(0, colon);
        std::string raw = line.substr(colon + 1);
        if (!raw.empty() && raw[0] == ' ') raw.erase(0, 1);
        if (key == "flow") {
            std::istringstream in(raw);
            FlowLine f;
            if (in >> f.from >> f.to) bb.flows.push_back(f);
            continue;
        }
        if (key == "beat") {
            bb.beats.emplace_back();
            bb.beats.back().id = std::atoi(raw.c_str());
            continue;
        }
        if (bb.beats.empty()) continue;
        Beat& b = bb.beats.back();
        if (key == "frame") {
            std::istringstream in(raw);
            in >> b.x >> b.y >> b.w >> b.h;
        } else if (key == "color") {
            b.color = raw;
        } else if (key == "title") {
            b.title = unescapeValue(raw);
        } else if (key == "text") {
            b.text = unescapeValue(raw);
        } else if (key == "image" && !raw.empty()) {
            b.image = std::make_shared<const std::string>(raw);
        }
    }
    // Ids repetidos ou ausentes ganham ids novos; linhas para beats que não existem somem.
    int next = 1;
    for (const Beat& b : bb.beats) next = std::max(next, b.id + 1);
    std::vector<int> seen;
    for (Beat& b : bb.beats) {
        if (b.id <= 0 || std::find(seen.begin(), seen.end(), b.id) != seen.end()) b.id = next++;
        seen.push_back(b.id);
        // Posição e tamanho dentro de limites sãos: NaN, infinito ou 1e300 vindos de um arquivo
        // travariam o desenho do quadro.
        b.x = finiteIn(b.x, -1e6, 1e6, 0);
        b.y = finiteIn(b.y, -1e6, 1e6, 0);
        b.w = finiteIn(b.w, 80, 10000, 240);
        b.h = finiteIn(b.h, 60, 10000, 150);
    }
    bb.flows.erase(std::remove_if(bb.flows.begin(), bb.flows.end(),
                                  [&](const FlowLine& f) { return !bb.beat(f.from) || !bb.beat(f.to) || f.from == f.to; }),
                   bb.flows.end());
    return bb;
}
}  // namespace

namespace {
// Ênfase do Fountain: *itálico*, **negrito**, ***os dois*** e _sublinhado_; "\*" e "\_" são o
// caractere de verdade. Cada marcador liga ou desliga a ênfase correspondente; um que não fecha no
// mesmo parágrafo fica como texto (como em "5 * 3"). "___" (linha de assinatura) é sempre texto.
void readEmphasis(Paragraph& p) {
    if (p.text.find_first_of(U"*_") == std::u32string::npos) return;
    struct Piece {
        char32_t c = 0;
        int run = 0;              // > 0: uma sequência de marcadores iguais
        unsigned char toggle = 0; // a ênfase que ela liga ou desliga
        bool literal = false;
    };
    std::vector<Piece> pieces;
    const std::u32string& t = p.text;
    for (size_t i = 0; i < t.size(); ++i) {
        const char32_t c = t[i];
        if (c == U'\\' && i + 1 < t.size() && (t[i + 1] == U'*' || t[i + 1] == U'_')) {
            pieces.push_back({t[i + 1], 0, 0, true});
            ++i;
        } else if (c == U'*' || c == U'_') {
            size_t j = i;
            while (j < t.size() && t[j] == c) ++j;
            const int n = static_cast<int>(j - i);
            const unsigned char toggle = c == U'_' ? kUnderline : n == 1 ? kItalic : n == 2 ? kBold : kBold | kItalic;
            pieces.push_back({c, n, toggle, c == U'_' ? n > 1 : n > 3});
            i = j - 1;
        } else {
            pieces.push_back({c, 0, 0, false});
        }
    }
    // A ênfase que sobra aberta no fim: o marcador que a abriu vira texto, e a conta recomeça.
    for (size_t guard = 0; guard <= pieces.size(); ++guard) {
        unsigned char state = 0;
        int openedBy[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
        for (size_t k = 0; k < pieces.size(); ++k) {
            if (!pieces[k].run || pieces[k].literal) continue;
            for (unsigned char bit : {kBold, kItalic, kUnderline})
                if ((pieces[k].toggle & bit) && !(state & bit)) openedBy[bit] = static_cast<int>(k);
            state ^= pieces[k].toggle;
        }
        if (!state) break;
        for (unsigned char bit : {kBold, kItalic, kUnderline})
            if ((state & bit) && openedBy[bit] >= 0) pieces[openedBy[bit]].literal = true;
    }
    std::u32string text;
    std::vector<unsigned char> style;
    unsigned char state = 0;
    for (const Piece& pc : pieces) {
        if (pc.run && !pc.literal) {
            state ^= pc.toggle;
            continue;
        }
        const int n = pc.run ? pc.run : 1;
        text.append(n, pc.c);
        style.insert(style.end(), n, state);
    }
    p.text = std::move(text);
    p.style = std::move(style);
    p.normalize();
}

std::u32string marked(const Paragraph& p, bool escape) {
    const int n = static_cast<int>(p.text.size());
    // Espaços entre duas partes de mesma ênfase ficam com ela; nas pontas, sem (o Fountain não aceita
    // "** palavra**").
    std::vector<unsigned char> eff(n, kPlain);
    for (int i = 0; i < n; ++i) {
        if (!isSpace(p.text[i])) { eff[i] = p.styleAt(i); continue; }
        int a = i - 1, b = i + 1;
        while (a >= 0 && isSpace(p.text[a])) --a;
        while (b < n && isSpace(p.text[b])) ++b;
        if (a >= 0 && b < n && p.styleAt(a) == p.styleAt(b)) eff[i] = p.styleAt(a);
    }
    auto stars = [](unsigned char bits) {
        bits &= kBold | kItalic;
        return bits == kItalic ? std::u32string(U"*") : bits == kBold ? std::u32string(U"**")
               : bits ? std::u32string(U"***") : std::u32string();
    };
    std::u32string out;
    unsigned char cur = kPlain;
    // Fecha o que acaba antes de abrir o que começa: _**assim**_.
    auto change = [&](unsigned char next) {
        const unsigned char off = cur & ~next, on = next & ~cur;
        out += stars(off);
        if (off & kUnderline) out += U'_';
        if (on & kUnderline) out += U'_';
        out += stars(on);
        cur = next;
    };
    for (int i = 0; i < n; ++i) {
        if (eff[i] != cur) change(eff[i]);
        if (escape && (p.text[i] == U'*' || p.text[i] == U'_')) out += U'\\';
        out += p.text[i];
    }
    change(kPlain);
    return out;
}

// O texto do parágrafo com os marcadores de ênfase. Asteriscos do próprio texto só ganham "\" quando,
// sem ele, seriam lidos como ênfase.
std::u32string withEmphasis(const Paragraph& p) {
    std::u32string plain = marked(p, false);
    Paragraph back{p.type, plain};
    readEmphasis(back);
    Paragraph want = p;
    want.normalize();
    return back.text == want.text && back.style == want.style ? plain : marked(p, true);
}

// Os espaços das pontas saem sem tirar a ênfase do resto.
Paragraph trimmed(Paragraph p) {
    int end = static_cast<int>(p.text.size());
    while (end > 0 && isSpace(p.text[end - 1])) --end;
    p.erase(end);
    int start = 0;
    while (start < end && isSpace(p.text[start])) ++start;
    p.erase(0, start);
    return p;
}
}  // namespace

Document parseFountain(const std::string& utf8In, bool parseTitlePage) {
    auto cast = readCast(utf8In);
    BeatBoard board = parseTitlePage ? readBoard(utf8In) : BeatBoard{};
    RelationMap relations = parseTitlePage ? readRelations(utf8In) : RelationMap{};
    StoryStructure structure = parseTitlePage ? readStructure(utf8In) : StoryStructure{};
    std::string src = removeComments(utf8In);
    // Normaliza fins de linha e remove BOM.
    if (src.size() >= 3 && static_cast<unsigned char>(src[0]) == 0xEF &&
        static_cast<unsigned char>(src[1]) == 0xBB && static_cast<unsigned char>(src[2]) == 0xBF)
        src.erase(0, 3);
    std::vector<std::u32string> lines;
    {
        std::string cur;
        for (size_t i = 0; i < src.size(); ++i) {
            char c = src[i];
            if (c == '\r') {
                if (i + 1 < src.size() && src[i + 1] == '\n') ++i;
                lines.push_back(utf8ToU32(cur));
                cur.clear();
            } else if (c == '\n') {
                lines.push_back(utf8ToU32(cur));
                cur.clear();
            } else {
                cur.push_back(c);
            }
        }
        lines.push_back(utf8ToU32(cur));
    }

    Document doc;
    size_t i = 0;

    // Página de rosto: "Chave: valor" no início do arquivo, até a primeira linha em branco.
    if (parseTitlePage && !lines.empty()) {
        const auto& first = lines[0];
        size_t colon = first.find(U':');
        bool isKey = colon != std::u32string::npos && colon > 0 && isTitleKey(first.substr(0, colon)) &&
                     !looksLikeSceneHeading(first) && !looksLikeTransition(trim(first));
        if (isKey) {
            std::string key;
            std::u32string value;
            auto flush = [&] {
                if (!key.empty()) doc.titlePage.emplace_back(key, u32ToUtf8(trim(value)));
                key.clear();
                value.clear();
            };
            for (; i < lines.size(); ++i) {
                const auto& l = lines[i];
                if (trim(l).empty()) { ++i; break; }
                bool continuation = !l.empty() && (l[0] == U' ' || l[0] == U'\t');
                size_t c = l.find(U':');
                if (!continuation && c != std::u32string::npos) {
                    flush();
                    key = u32ToUtf8(trim(l.substr(0, c)));
                    value = trim(l.substr(c + 1));
                } else {
                    if (!value.empty()) value += U"\n";
                    value += trim(l);
                }
            }
            flush();
        }
    }

    auto isBlank = [&](size_t k) { return k >= lines.size() || trim(lines[k]).empty(); };
    bool inDialogue = false;
    size_t lastScene = std::string::npos, scannedForScene = 0;  // para as sinopses "= texto"

    for (; i < lines.size(); ++i) {
        const std::u32string& raw = lines[i];
        std::u32string l = trim(raw);

        if (l.empty()) {
            if (inDialogue && raw.size() >= 2 && raw == U"  ") {
                doc.paragraphs.push_back({Element::Dialogue, U""});
                continue;
            }
            inDialogue = false;
            continue;
        }

        const bool prevBlank = i == 0 || isBlank(i - 1);
        const bool nextBlank = isBlank(i + 1);

        if (inDialogue) {
            if (l[0] == U'(')
                doc.paragraphs.push_back({Element::Parenthetical, l});
            else
                doc.paragraphs.push_back({Element::Dialogue, l});
            continue;
        }

        if (l[0] == U'=' && l.rfind(U"===", 0) != 0) {
            // Sinopse "= texto": pertence ao último cabeçalho de cena. A busca continua de onde
            // parou na sinopse anterior, então cada parágrafo é olhado uma vez só.
            for (; scannedForScene < doc.paragraphs.size(); ++scannedForScene)
                if (doc.paragraphs[scannedForScene].type == Element::SceneHeading) lastScene = scannedForScene;
            if (lastScene != std::string::npos) {
                Paragraph& scene = doc.paragraphs[lastScene];
                const std::u32string syn = trim(l.substr(1));
                if (!scene.synopsis.empty() && !syn.empty()) scene.synopsis += U" ";
                scene.synopsis += syn;
            }
            continue;
        }
        if (l[0] == U'#') continue;  // seções
        if (l.rfind(U"===", 0) == 0) continue;                                        // quebra de página

        if (l[0] == U'!') {
            doc.paragraphs.push_back({Element::Action, trim(l.substr(1))});
            continue;
        }
        if (l[0] == U'.' && l.size() > 1 && l[1] != U'.') {
            doc.paragraphs.push_back({Element::SceneHeading, stripSceneNumber(trim(l.substr(1)))});
            continue;
        }
        if (l[0] == U'@') {
            std::u32string name = trim(l.substr(1));
            const bool dual = !name.empty() && name.back() == U'^';
            if (dual) name = trim(name.substr(0, name.size() - 1));
            doc.paragraphs.push_back({Element::Character, name});
            doc.paragraphs.back().dual = dual;
            inDialogue = !nextBlank;
            continue;
        }
        if (l[0] == U'>') {
            if (l.back() == U'<')
                doc.paragraphs.push_back({Element::Action, trim(l.substr(1, l.size() - 2))});
            else
                doc.paragraphs.push_back({Element::Transition, trim(l.substr(1))});
            continue;
        }
        if (prevBlank && looksLikeSceneHeading(l)) {
            doc.paragraphs.push_back({Element::SceneHeading, stripSceneNumber(l)});
            continue;
        }
        if (prevBlank && nextBlank && looksLikeTransition(l)) {
            doc.paragraphs.push_back({Element::Transition, l});
            continue;
        }
        if (prevBlank && !nextBlank && looksLikeCharacterCue(l)) {
            std::u32string name = l;
            const bool dual = !name.empty() && name.back() == U'^';
            if (dual) name = trim(name.substr(0, name.size() - 1));
            doc.paragraphs.push_back({Element::Character, name});
            doc.paragraphs.back().dual = dual;
            inDialogue = true;
            continue;
        }
        doc.paragraphs.push_back({Element::Action, l});
    }

    for (Paragraph& p : doc.paragraphs) readEmphasis(p);
    doc.cast = std::move(cast);
    doc.board = std::move(board);
    doc.relations = std::move(relations);
    doc.structure = std::move(structure);
    if (parseTitlePage) doc.dictionary = readDictionary(utf8In);
    doc.ensureNotEmpty();
    return doc;
}

std::string writeFountain(const Document& doc, bool writeTitlePage) {
    std::ostringstream out;
    if (writeTitlePage && !doc.titlePage.empty()) {
        for (const auto& kv : doc.titlePage) {
            if (kv.second.find('\n') == std::string::npos) {
                out << kv.first << ": " << kv.second << "\n";
            } else {
                out << kv.first << ":\n";
                std::istringstream vs(kv.second);
                std::string vl;
                while (std::getline(vs, vl)) out << "   " << vl << "\n";
            }
        }
        out << "\n";
    }

    bool first = true;
    Element prev = Element::Action;
    const std::vector<int> sides = dualSides(doc);
    for (size_t pi = 0; pi < doc.paragraphs.size(); ++pi) {
        const Paragraph& p = doc.paragraphs[pi];
        std::u32string t = trim(p.text);
        if (t.empty() && p.type != Element::Dialogue) continue;

        const bool speechContinues =
            (p.type == Element::Dialogue || p.type == Element::Parenthetical) &&
            (prev == Element::Character || prev == Element::Dialogue || prev == Element::Parenthetical) &&
            !first;
        if (!first) out << (speechContinues ? "\n" : "\n\n");

        // O texto já com os marcadores de ênfase; a detecção dos elementos olha esse texto, como a leitura.
        const Paragraph body = trimmed(p);
        const std::u32string m = withEmphasis(body);
        std::u32string line;
        switch (p.type) {
            case Element::SceneHeading:
                line = toUpper(m);
                if (!looksLikeSceneHeading(line)) line = U"." + line;
                break;
            case Element::Action:
                line = m;
                if (looksLikeSceneHeading(t) || looksLikeTransition(t) || looksLikeCharacterCue(t) ||
                    looksLikeSceneHeading(m) || looksLikeTransition(m) || looksLikeCharacterCue(m) ||
                    m[0] == U'.' || m[0] == U'@' || m[0] == U'>' || m[0] == U'!' || m[0] == U'#' ||
                    m[0] == U'=' || m[0] == U'~')
                    line = U"!" + m;
                break;
            case Element::Character:
                line = toUpper(m);
                if (!looksLikeCharacterCue(line) || looksLikeSceneHeading(line)) line = U"@" + line;
                if (sides[pi] == 2) line += U" ^";  // diálogo duplo
                break;
            case Element::Parenthetical:
                // Os parênteses ficam fora dos marcadores, para a leitura reconhecer o parentético.
                if (t.size() >= 2 && t.front() == U'(' && t.back() == U')') {
                    Paragraph inner = body;
                    inner.erase(static_cast<int>(inner.text.size()) - 1);
                    inner.erase(0, 1);
                    line = U"(" + withEmphasis(inner) + U")";
                } else {
                    line = m;
                    if (line.front() != U'(') line = U"(" + line;
                    if (line.back() != U')') line += U")";
                }
                break;
            case Element::Dialogue:
                line = t.empty() ? U"  " : m;
                break;
            case Element::Transition:
                line = toUpper(m);
                if (!looksLikeTransition(line)) line = U">" + line;
                break;
            default:
                line = m;
        }
        out << u32ToUtf8(line);
        if (p.type == Element::SceneHeading && !trim(p.synopsis).empty())
            out << "\n= " << u32ToUtf8(trim(p.synopsis));
        prev = p.type;
        first = false;
    }
    out << "\n";
    if (!doc.cast.empty()) {
        out << "\n" << kCastBlock << "\n";
        for (const CharacterInfo& c : doc.cast) {
            out << "name: " << escapeValue(c.name) << "\n";
            const std::pair<const char*, const std::u32string*> fields[] = {
                {"age", &c.age}, {"occupation", &c.occupation}, {"role", &c.role},
                {"traits", &c.traits}, {"synopsis", &c.synopsis}};
            for (const auto& [key, value] : fields)
                if (!value->empty()) out << key << ": " << escapeValue(*value) << "\n";
            if (!c.photo.empty()) out << "photo: " << c.photo << "\n";
            out << "\n";
        }
        out << "*/\n";
    }
    if (writeTitlePage && !doc.board.empty()) {
        out << "\n" << kBoardBlock << "\n";
        for (const Beat& b : doc.board.beats) {
            out << "beat: " << b.id << "\n";
            out << "frame: " << b.x << " " << b.y << " " << b.w << " " << b.h << "\n";
            out << "color: " << b.color << "\n";
            if (!b.title.empty()) out << "title: " << escapeValue(b.title) << "\n";
            if (!b.text.empty()) out << "text: " << escapeValue(b.text) << "\n";
            if (b.image && !b.image->empty()) out << "image: " << *b.image << "\n";
            out << "\n";
        }
        for (const FlowLine& f : doc.board.flows) out << "flow: " << f.from << " " << f.to << "\n";
        out << "*/\n";
    }
    if (writeTitlePage && !doc.structure.empty()) {
        out << "\n" << kStructureBlock << "\n";
        if (!doc.structure.preset.empty()) out << "preset: " << doc.structure.preset << "\n";
        for (const StoryAct& a : doc.structure.acts) {
            out << "act: " << escapeValue(a.name) << "\n";
            if (!a.subtitle.empty()) out << "sub: " << escapeValue(a.subtitle) << "\n";
            out << "end: " << a.end << "\ncolor: " << a.color << "\n";
        }
        for (const StoryBeat& b : doc.structure.beats) out << "beat: " << b.at << " " << escapeValue(b.name) << "\n";
        out << "*/\n";
    }
    if (writeTitlePage && !doc.dictionary.empty()) {
        out << "\n" << kDictionaryBlock << "\n";
        for (const std::u32string& w : doc.dictionary) out << "word: " << escapeValue(w) << "\n";
        out << "*/\n";
    }
    if (writeTitlePage && !doc.relations.empty()) {
        out << "\n" << kRelationsBlock << "\n";
        for (const CharacterNode& n : doc.relations.nodes)
            out << "node: " << n.x << " " << n.y << " " << escapeValue(n.name) << "\n";
        for (const Relationship& r : doc.relations.links) {
            out << "\nlink: " << escapeValue(r.a) << "\nwith: " << escapeValue(r.b) << "\nkind: "
                << relationKindKey(r.kind) << "\n";
            if (!r.label.empty()) out << "label: " << escapeValue(r.label) << "\n";
        }
        out << "*/\n";
    }
    return out.str();
}
