#include "fdx.h"

#include <algorithm>
#include <cstdlib>
#include <sstream>
#include <vector>

namespace {

// A próxima ocorrência de um texto a partir de uma posição, guardada entre chamadas. Enquanto a
// leitura só avança, cada trecho do arquivo é varrido uma vez: sem isso, procurar <DualDialogue> ou
// <SceneProperties> a cada parágrafo percorria o resto do arquivo de novo (quadrático).
class NextOf {
public:
    NextOf(const std::string& text, const char* needle) : text_(text), needle_(needle) {}
    size_t from(size_t pos) {
        if (pos < searchedFrom_ || (found_ != std::string::npos && found_ < pos)) {
            found_ = text_.find(needle_, pos);
            searchedFrom_ = pos;
        }
        return found_;
    }

private:
    const std::string& text_;
    const char* needle_;
    size_t searchedFrom_ = std::string::npos, found_ = std::string::npos;
};

std::string xmlEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out.push_back(c);
        }
    }
    return out;
}

std::string xmlUnescape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') { out.push_back(s[i]); continue; }
        size_t semi = s.find(';', i);
        if (semi == std::string::npos || semi - i > 10) { out.push_back('&'); continue; }
        std::string ent = s.substr(i + 1, semi - i - 1);
        if (ent == "amp") out += '&';
        else if (ent == "lt") out += '<';
        else if (ent == "gt") out += '>';
        else if (ent == "quot") out += '"';
        else if (ent == "apos") out += '\'';
        else if (!ent.empty() && ent[0] == '#') {
            long cp = (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X'))
                          ? std::strtol(ent.c_str() + 2, nullptr, 16)
                          : std::strtol(ent.c_str() + 1, nullptr, 10);
            if (cp > 0) out += u32ToUtf8(static_cast<char32_t>(cp));
        } else {
            out += s.substr(i, semi - i + 1);
        }
        i = semi;
    }
    return out;
}

std::string attribute(const std::string& tag, const std::string& name) {
    std::string key = name + "=\"";
    size_t p = tag.find(key);
    if (p == std::string::npos) return {};
    p += key.size();
    size_t e = tag.find('"', p);
    return e == std::string::npos ? std::string{} : xmlUnescape(tag.substr(p, e - p));
}

Element elementFromFdx(const std::string& t) {
    if (t == "Scene Heading") return Element::SceneHeading;
    if (t == "Character") return Element::Character;
    if (t == "Parenthetical") return Element::Parenthetical;
    if (t == "Dialogue") return Element::Dialogue;
    if (t == "Transition") return Element::Transition;
    return Element::Action;  // Action, General, Shot, etc.
}

}  // namespace

std::string writeFdx(const Document& doc) {
    std::ostringstream o;
    o << "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\" ?>\n";
    o << "<FinalDraft DocumentType=\"Script\" Template=\"No\" Version=\"5\">\n";
    o << "  <Content>\n";
    const std::vector<int> sides = dualSides(doc);
    const size_t n = doc.paragraphs.size();
    for (size_t i = 0; i < n; ++i) {
        const Paragraph& p = doc.paragraphs[i];
        // Diálogo duplo: as duas falas vão juntas dentro de <DualDialogue>.
        if (sides[i] == 1 && (i == 0 || sides[i - 1] == 0))
            o << "    <Paragraph>\n      <DualDialogue>\n";
        o << "    <Paragraph Type=\"" << elementFdxName(p.type) << "\">\n";
        if (p.type == Element::SceneHeading && !p.synopsis.empty()) {
            o << "      <SceneProperties>\n        <Summary>\n";
            o << "          <Paragraph Type=\"Action\"><Text>" << xmlEscape(u32ToUtf8(p.synopsis))
              << "</Text></Paragraph>\n";
            o << "        </Summary>\n      </SceneProperties>\n";
        }
        // Um <Text> por trecho de mesma ênfase, com o atributo Style do Final Draft.
        if (p.text.empty()) o << "      <Text></Text>\n";
        for (size_t a = 0; a < p.text.size();) {
            const unsigned char st = p.styleAt(static_cast<int>(a));
            size_t b = a + 1;
            while (b < p.text.size() && p.styleAt(static_cast<int>(b)) == st) ++b;
            std::string styleAttr;
            static const std::pair<unsigned char, const char*> kStyles[] = {
                {kBold, "Bold"}, {kItalic, "Italic"}, {kUnderline, "Underline"}};
            for (const auto& [bit, name] : kStyles)
                if (st & bit) styleAttr += (styleAttr.empty() ? "" : "+") + std::string(name);
            o << "      <Text";
            if (!styleAttr.empty()) o << " Style=\"" << styleAttr << "\"";
            o << ">" << xmlEscape(u32ToUtf8(p.text.substr(a, b - a))) << "</Text>\n";
            a = b;
        }
        o << "    </Paragraph>\n";
        if (sides[i] == 2 && (i + 1 == n || sides[i + 1] != 2))
            o << "      </DualDialogue>\n    </Paragraph>\n";
    }
    o << "  </Content>\n";

    if (!doc.titlePage.empty()) {
        o << "  <TitlePage>\n    <Content>\n";
        auto para = [&](const std::string& text, const char* align) {
            o << "      <Paragraph Alignment=\"" << align << "\" Type=\"Text\">\n";
            o << "        <Text>" << xmlEscape(text) << "</Text>\n";
            o << "      </Paragraph>\n";
        };
        for (const char* key : {"Title", "Credit", "Author"}) {
            std::string v = doc.titleValue(key);
            if (v.empty()) continue;
            std::istringstream vs(v);
            std::string line;
            while (std::getline(vs, line)) para(line, "Center");
            para("", "Center");
        }
        std::string contact = doc.titleValue("Contact");
        std::istringstream cs(contact);
        std::string line;
        while (std::getline(cs, line)) para(line, "Left");
        o << "    </Content>\n  </TitlePage>\n";
    }
    o << "</FinalDraft>\n";
    return o.str();
}

Document parseFdx(const std::string& xml) {
    Document doc;
    size_t cStart = xml.find("<Content");
    if (cStart == std::string::npos) { doc.ensureNotEmpty(); return doc; }
    size_t cEnd = xml.find("</Content>", cStart);
    if (cEnd == std::string::npos) cEnd = xml.size();

    size_t pos = cStart;
    bool inDual = false;
    int dualCues = 0;
    NextOf nextDual(xml, "<DualDialogue"), nextProps(xml, "<SceneProperties"), nextText(xml, "<Text");
    while (true) {
        size_t p = xml.find("<Paragraph", pos);
        // Fim de um bloco <DualDialogue> antes do próximo parágrafo.
        if (inDual) {
            size_t dEnd = xml.find("</DualDialogue>", pos);
            if (dEnd != std::string::npos && (p == std::string::npos || dEnd < p)) {
                inDual = false;
                size_t outer = xml.find("</Paragraph>", dEnd);
                pos = outer == std::string::npos ? dEnd + 15 : outer + 12;
                continue;
            }
        }
        if (p == std::string::npos || p >= cEnd) break;
        size_t tagEnd = xml.find('>', p);
        if (tagEnd == std::string::npos) break;
        std::string tag = xml.substr(p, tagEnd - p + 1);
        // <Paragraph><DualDialogue>...: os parágrafos de dentro são lidos normalmente.
        size_t dd = nextDual.from(tagEnd);
        size_t nextPara = xml.find("<Paragraph", tagEnd);
        if (dd != std::string::npos && dd < nextPara && nextText.from(tagEnd) > dd) {
            const size_t ddEnd = xml.find('>', dd);
            if (ddEnd == std::string::npos) break;  // <DualDialogue sem fim: o arquivo acabou aqui
            inDual = true;
            dualCues = 0;
            pos = ddEnd + 1;
            continue;
        }
        Paragraph para;
        para.type = elementFromFdx(attribute(tag, "Type"));
        if (tag.size() >= 2 && tag[tag.size() - 2] == '/') {  // <Paragraph ... />
            doc.paragraphs.push_back(para);
            pos = tagEnd + 1;
            continue;
        }
        // <SceneProperties> pode conter parágrafos aninhados (a sinopse); trata antes.
        size_t searchFrom = tagEnd;
        std::string summary;
        size_t sp = nextProps.from(tagEnd);
        size_t firstClose = xml.find("</Paragraph>", tagEnd);
        if (sp != std::string::npos && sp < firstClose) {
            size_t spEnd = xml.find("</SceneProperties>", sp);
            if (spEnd != std::string::npos) {
                std::string props = xml.substr(sp, spEnd - sp);
                size_t t = 0;
                while ((t = props.find("<Text", t)) != std::string::npos) {
                    size_t te = props.find('>', t);
                    size_t tc = props.find("</Text>", te);
                    if (te == std::string::npos || tc == std::string::npos) break;
                    if (!summary.empty()) summary += " ";
                    summary += xmlUnescape(props.substr(te + 1, tc - te - 1));
                    t = tc + 7;
                }
                searchFrom = spEnd + 18;
            }
        }
        const size_t bodyStart = searchFrom == tagEnd ? tagEnd + 1 : searchFrom;
        size_t close = xml.find("</Paragraph>", searchFrom);
        if (close == std::string::npos) close = cEnd;
        close = std::max(close, bodyStart);  // XML quebrado: nunca um trecho de tamanho negativo
        std::string body = xml.substr(bodyStart, close - bodyStart);
        para.synopsis = utf8ToU32(summary);
        size_t t = 0;
        while ((t = body.find("<Text", t)) != std::string::npos) {
            size_t te = body.find('>', t);
            if (te == std::string::npos) break;
            if (body[te - 1] == '/') { t = te + 1; continue; }
            size_t tc = body.find("</Text>", te);
            if (tc == std::string::npos) break;
            // Style="Bold+Italic+Underline" (o Final Draft tem outros, como AllCaps, que não entram).
            const std::string styleAttr = attribute(body.substr(t, te - t + 1), "Style");
            unsigned char st = kPlain;
            if (styleAttr.find("Bold") != std::string::npos) st |= kBold;
            if (styleAttr.find("Italic") != std::string::npos) st |= kItalic;
            if (styleAttr.find("Underline") != std::string::npos) st |= kUnderline;
            para.insert(static_cast<int>(para.text.size()), utf8ToU32(xmlUnescape(body.substr(te + 1, tc - te - 1))), st);
            t = tc + 7;
        }
        if (inDual && para.type == Element::Character) para.dual = ++dualCues >= 2;
        doc.paragraphs.push_back(para);
        pos = close + 12;
    }

    // Página de rosto: título = primeira linha centralizada não vazia.
    size_t tp = xml.find("<TitlePage");
    if (tp != std::string::npos) {
        std::vector<std::string> centered;
        size_t q = tp;
        while ((q = xml.find("<Text", q)) != std::string::npos) {
            size_t te = xml.find('>', q);
            size_t tc = xml.find("</Text>", te);
            if (te == std::string::npos || tc == std::string::npos) break;
            std::string s = xmlUnescape(xml.substr(te + 1, tc - te - 1));
            if (!s.empty()) centered.push_back(s);
            q = tc + 7;
        }
        if (!centered.empty()) doc.setTitleValue("Title", centered[0]);
        if (centered.size() > 2) {
            doc.setTitleValue("Credit", centered[1]);
            doc.setTitleValue("Author", centered[2]);
        }
    }
    doc.ensureNotEmpty();
    return doc;
}
