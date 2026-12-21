// Implementação do RenderService (Fase H). Ver render_service.hpp para
// o que é semântica provada e o que é modelo.
#include "render_service.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>

#include "font_data.hpp"
#include "ptbr_full_text.hpp"
#include "small_font_data.hpp"

namespace {

std::string num(int v) { return std::to_string(v); }

// Texto é branco (diálogo sobre fundo preto no original vivo; a cor
// exata do GDI é PALETTEINDEX do WINCTX, docs/pixel_compare.md).
// Cor de índice para retângulos/fill: RenderService::indexColor,
// resolvida na paleta global corrente (último sprite MRS).
const Rgba kTextColor{255, 255, 255, 255};
// Protagonista (mini-ISA 0x04 id 0): amarelo quente legivel sobre
// o preto da caixa, distinto do branco de NPC/narracao.
const Rgba kProtagonistColor{255, 214, 120, 255};
// Espaco de exibicao: a formula antiga [0xc]/2=8 px era da metrica
// estreita original; com a fonte D (avanco medio ~8 px/letra e
// espaco da tabela de 3 px) 8 px abria buracos entre palavras e
// antes de virgula. 4 px mantem separacao sem estourar a caixa.
constexpr int kSpaceAdvance = 4;

bool isLetterByte(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c >= 192;
}
// Normalizacao so de exibicao (script/traducao intactos): pontuacao
// colada na palavra seguinte ganha um espaco ("Mentiroso!Voce",
// "agora!Bem,nos", "natacao,acho" da traducao). Nao mexe em
// reticencias, decimal, repeticao de !/? nem aspas de fechamento.
// Traducao SekaiVN (bytes provados no Datebr): apostrofo apos vogal
// substitui acento agudo em formas fechadas (e'=e-acute, so'=so-acute,
// pe'=pe-acute...), muitas vezes colado na palavra seguinte
// ("pe'para", "e'tao"). Dicionario fechado auditado no corpus:
// fora dele o apostrofo e aspas/nome ("Sonoko'", "Final VII'") e
// fica. Palavras coladas sem pontuacao so as auditadas uma a uma
// ("queroso-acute", "oque" x146); o resto seria chute.
std::string normalizePortugueseWord(const std::string& word) {
    static const struct { const char* from; const char* to; } kAccent[] = {
        {"e", "\xe9"}, {"E", "\xc9"}, {"so", "s\xf3"}, {"So", "S\xf3"},
        {"esta", "est\xe1"}, {"Esta", "Est\xe1"},
        {"sera", "ser\xe1"}, {"Sera", "Ser\xe1"},
        {"ja", "j\xe1"}, {"Ja", "J\xe1"}, {"la", "l\xe1"}, {"La", "L\xe1"},
        {"va", "v\xe1"}, {"Va", "V\xe1"}, {"ta", "t\xe1"}, {"Ta", "T\xe1"},
        {"da", "d\xe1"}, {"Da", "D\xe1"}, {"ha", "h\xe1"}, {"Ha", "H\xe1"},
        {"pe", "p\xe9"}, {"Pe", "P\xe9"}, {"fa", "f\xe1"}, {"Fa", "F\xe1"},
        {"cafe", "caf\xe9"}, {"Cafe", "Caf\xe9"},
        {"encontrara", "encontrar\xe1"}, {"havera", "haver\xe1"},
        {"cruzara", "cruzar\xe1"},
    };
    static const struct { const char* from; const char* to; } kGlued[] = {
        {"queros\xf3", "quero s\xf3"}, {"voc\xea" "est\xe1", "voc\xea est\xe1"},
        {"voc\xea" "conhece", "voc\xea conhece"},
        {"pravoc\xea", "pra voc\xea"}, {"precisoque", "preciso que"},
        {"maisimportante", "mais importante"}, {"oque", "o que"},
        {"Oque", "O que"}, {"doque", "do que"}, {"Doque", "Do que"},
        {"porfavor", "por favor"}, {"Porfavor", "Por favor"},
        {"denovo", "de novo"}, {"Denovo", "De novo"},
        {"derrepente", "de repente"}, {"voute", "vou te"},
        {"quete", "que te"}, {"queo", "que o"}, {"todavez", "toda vez"},
    };
    // Subpalavras separadas por pontuacao ("OK,Oque"): cada uma
    // passa pelo dicionario, separadores ficam.
    std::string out;
    size_t i = 0;
    while (i < word.size()) {
        if (!isLetterByte(word[i])) { out.push_back(word[i++]); continue; }
        size_t e = i;
        while (e < word.size() &&
               (isLetterByte(word[e]) || word[e] == '\''))
            ++e;
        const std::string core = word.substr(i, e - i);
        std::string done = core;
        for (const auto& g : kGlued)
            if (core == g.from) done = g.to;
        if (done == core) {
            const size_t apos = core.find('\'');
            if (apos != std::string::npos) {
                const std::string stem = core.substr(0, apos);
                for (const auto& a : kAccent) {
                    if (stem == a.from) {
                        const std::string rest = core.substr(apos + 1);
                        done = a.to;
                        if (!rest.empty() && isLetterByte(rest[0]))
                            done += " ";
                        done += rest;
                        break;
                    }
                }
            }
        }
        out += done;
        i = e;
    }
    return out;
}
std::string normalizeWord(const std::string& word, bool portuguese = false) {
    const std::string base =
        portuguese ? normalizePortugueseWord(word) : word;
    std::string out;
    for (size_t i = 0; i < base.size(); ++i) {
        const unsigned char c = base[i];
        out.push_back(char(c));
        if ((c == ',' || c == '.' || c == '!' || c == '?' || c == ';' ||
             c == ':') && i + 1 < base.size() &&
            isLetterByte(base[i + 1])) {
            // Decimal/abreviatura numerica nao e frase nova.
            if (c == '.' && i > 0 && base[i - 1] >= '0' && base[i - 1] <= '9')
                continue;
            out.push_back(' ');
        }
    }
    return out;
}
bool startsWithPunctuation(const std::string& word) {
    if (word.empty()) return false;
    const char c = word[0];
    return c == ',' || c == '.' || c == '!' || c == '?' || c == ';' ||
           c == ':' || c == ')' || c == ']' || c == '"';
}


// ---- Camada de texto completo pt-br (secao 66) ----
// Os 229 corpos encurtados por capacidade da traducao propria
// (secao 55) sao substituidos so na exibicao: chave membro+pc da
// instrucao e conferencia do texto encurtado esperado byte a byte.
// A VM, o script e o SAVE nunca veem a camada (o SAVE guarda PCs
// absolutos; expandir o arquivo quebraria save entre idiomas).
// Tokens nao-texto (falante 0x04, controles, placeholders
// 0x09/0x0a/0x0c) sao copiados verbatim do corpo corrente; so o
// conteudo dos segmentos FF..00 muda. Qualquer divergencia
// (ingles/alemao/SekaiVN, placeholder fora de ordem, grupo de
// segmentos inesperado) desliga a substituicao naquele corpo.
struct PtbrTok {
    int kind;  // 0 segmento, 1 placeholder, 2 outro (verbatim)
    std::vector<uint8_t> bytes;
    std::string seg;
};
std::vector<PtbrTok> ptbrTokens(const std::vector<uint8_t>& body) {
    std::vector<PtbrTok> toks;
    size_t i = 0;
    while (i < body.size()) {
        const uint8_t b = body[i];
        if (b == 0xff) {
            size_t j = i + 1;
            while (j < body.size() && body[j] != 0x00) ++j;
            PtbrTok t{0, {}, std::string(body.begin() + i + 1,
                                         body.begin() + j)};
            toks.push_back(t);
            i = j < body.size() ? j + 1 : j;
        } else if ((b == 0x09 || b == 0x0a) && i + 3 < body.size()) {
            toks.push_back({1, std::vector<uint8_t>(
                                   body.begin() + i, body.begin() + i + 4),
                            {}});
            i += 4;
        } else if (b == 0x0c && i + 1 < body.size()) {
            toks.push_back({1, std::vector<uint8_t>(
                                   body.begin() + i, body.begin() + i + 2),
                            {}});
            i += 2;
        } else if ((b == 0x04 || b == 0x01 || b == 0x07 || b == 0x08 ||
                    b == 0x0b) && i + 1 < body.size()) {
            toks.push_back({2, std::vector<uint8_t>(
                                   body.begin() + i, body.begin() + i + 2),
                            {}});
            i += 2;
        } else {
            toks.push_back({2, {b}, {}});
            ++i;
        }
    }
    return toks;
}
std::string ptbrPlaceholderName(const std::vector<uint8_t>& bytes) {
    const char* kind = bytes[0] == 0x0c ? "CHAR"
                       : bytes[0] == 0x09 ? "STAT" : "VAR";
    return "{" + std::string(kind) + std::to_string(bytes[1]) + "}";
}
bool substitutePtbrFull(const std::string& member, size_t pc,
                        const std::vector<uint8_t>& body,
                        std::vector<uint8_t>& out) {
    const PtbrFullText* entry = nullptr;
    for (size_t k = 0; k < kPtbrFullTextCount; ++k) {
        if (member == kPtbrFullText[k].member &&
            pc == kPtbrFullText[k].pc) {
            entry = &kPtbrFullText[k];
            break;
        }
    }
    if (!entry) return false;
    const std::vector<PtbrTok> toks = ptbrTokens(body);
    std::string plain;
    std::vector<std::string> bodyPh;
    for (const auto& t : toks) {
        if (t.kind == 0) plain += t.seg;
        else if (t.kind == 1) {
            const std::string name = ptbrPlaceholderName(t.bytes);
            plain += name;
            bodyPh.push_back(name);
        }
    }
    if (plain != entry->expected) return false;
    // Trechos da versao completa entre placeholders, na ordem.
    const std::string full = entry->full;
    std::vector<std::string> runs;
    std::vector<std::string> fullPh;
    size_t pos = 0;
    while (pos < full.size()) {
        const size_t open = full.find('{', pos);
        if (open == std::string::npos) break;
        const size_t close = full.find('}', open);
        if (close == std::string::npos) return false;
        runs.push_back(full.substr(pos, open - pos));
        fullPh.push_back(full.substr(open, close - open + 1));
        pos = close + 1;
    }
    runs.push_back(full.substr(pos));
    if (fullPh != bodyPh) return false;
    // Grupos de segmentos separados por placeholders: nos 229
    // corpos cada grupo tem no maximo 1 segmento (medido na
    // geracao); grupo maior desliga a camada por seguranca.
    std::vector<std::vector<size_t>> groups(1);
    for (size_t k = 0; k < toks.size(); ++k) {
        if (toks[k].kind == 0) groups.back().push_back(k);
        else if (toks[k].kind == 1) groups.emplace_back();
    }
    if (groups.size() != runs.size()) return false;
    std::vector<std::string> segText(toks.size());
    for (size_t g = 0; g < groups.size(); ++g) {
        if (groups[g].size() > 1) return false;
        if (groups[g].empty()) {
            if (!runs[g].empty()) return false;
        } else {
            segText[groups[g][0]] = runs[g];
        }
    }
    out.clear();
    for (size_t k = 0; k < toks.size(); ++k) {
        if (toks[k].kind == 0) {
            out.push_back(0xff);
            out.insert(out.end(), segText[k].begin(), segText[k].end());
            out.push_back(0x00);
        } else {
            out.insert(out.end(), toks[k].bytes.begin(),
                       toks[k].bytes.end());
        }
    }
    return true;
}

uint32_t crc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return crc ^ 0xffffffffu;
}
uint32_t adler32(const uint8_t* data, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}
void putBe32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(uint8_t(v >> 24));
    out.push_back(uint8_t(v >> 16));
    out.push_back(uint8_t(v >> 8));
    out.push_back(uint8_t(v));
}
void pngChunk(std::vector<uint8_t>& out, const char* tag,
              const std::vector<uint8_t>& data) {
    putBe32(out, uint32_t(data.size()));
    const size_t crcStart = out.size();
    out.insert(out.end(), tag, tag + 4);
    out.insert(out.end(), data.begin(), data.end());
    putBe32(out, crc32(out.data() + crcStart, 4 + data.size()));
}

}  // namespace

int fxPhaseCount(int p, int q) {
    if (q < 1) q = 1;
    if (p < 1) p = 1;
    return (p + q - 1) / q;
}

namespace {
// Blocos interlaçados dos steppers 0x14/0x15/0x18/0x19 (e, com
// bound=size/2, 0x16/0x17/0x1a/0x1b): bloco k começa em
// k*p + phase*q, intervalo inclusivo de q+1 índices.
template <typename F>
void fxBlocks(int size, int p, int q, int phase, F&& emit) {
    if (p < 1 || q < 1 || size < 0) return;
    const int blocks = size / p + 1;
    for (int k = 0; k < blocks; ++k) {
        const int start = k * p + phase * q;
        for (int idx = start; idx <= start + q; ++idx) emit(idx);
    }
}
}  // namespace

std::vector<int> fxPhaseRows(int sub, int h, int p, int q, int phase,
                             int srcY) {
    std::vector<int> rows;
    if (h <= 0 || phase < 0) return rows;
    switch (sub) {
        case 1: {
            // 0x410e00: 9 ticks; tick<8 copia linhas phase, phase+8,
            // ... < h (interlace mod 8); tick 8 só invalida/conclui.
            if (phase >= 8) return rows;
            for (int r = phase; r < h; r += 8) rows.push_back(r);
            return rows;
        }
        case 0x14: {
            // 0x410f70: linhas de cima p/ baixo, bound idx<srcY+h.
            fxBlocks(h, p, q, phase, [&](int idx) {
                if (idx < srcY + h) rows.push_back(idx);
            });
            return rows;
        }
        case 0x15: {
            // 0x411190: espelho de baixo p/ cima, linha srcY+h-1-idx.
            fxBlocks(h, p, q, phase, [&](int idx) {
                if (idx < srcY + h) rows.push_back(srcY + h - 1 - idx);
            });
            return rows;
        }
        case 0x16:
        case 0x17: {
            // 0x4113c0 bordas->centro / 0x411670 centro->bordas.
            if (p < 1 || q < 1) return rows;
            const int bound = h / 2;
            for (int base = phase * q; base < bound; base += p) {
                for (int j = 0; j < q; ++j) {
                    const int r = base + j;
                    if (r >= bound) break;
                    if (sub == 0x16) {
                        rows.push_back(r);
                        rows.push_back(srcY + h - 1 - r);
                    } else {
                        rows.push_back(bound + r);
                        rows.push_back(bound - 1 - r);
                    }
                }
            }
            return rows;
        }
        case 0x1c: {
            // 0x412290 progressivo: fase tem phase+1 blocos, bloco k
            // em [k*p+phase*q, +q) exclusivo; copia idx<h e
            // idx<=srcY+h. Total de fases em fxPhaseTotal.
            if (p < 1 || q < 1) return rows;
            for (int k = 0; k <= phase; ++k) {
                const int start = k * p + phase * q;
                for (int idx = start; idx < start + q; ++idx)
                    if (idx < h && idx <= srcY + h) rows.push_back(idx);
            }
            return rows;
        }
        case 0x1e: {
            // 0x4124d0 síncrono: todas as fases num tick, fase k
            // cobre idx em [2*q*k, 2*q*k+q), linhas idx e
            // srcY+h-1-idx, bound idx<srcY+h; p é ignorado.
            if (q < 1 || phase >= h / 2) return rows;
            for (int idx = 2 * q * phase; idx < 2 * q * phase + q; ++idx) {
                if (idx >= srcY + h) continue;
                rows.push_back(idx);
                rows.push_back(srcY + h - 1 - idx);
            }
            return rows;
        }
        default:
            return rows;
    }
}

std::vector<int> fxPhaseCols(int sub, int w, int p, int q, int phase,
                             int srcX) {
    std::vector<int> cols;
    if (w <= 0 || phase < 0) return cols;
    switch (sub) {
        case 0x18: {
            // 0x411910: colunas esq->dir, bound idx<srcX+w.
            fxBlocks(w, p, q, phase, [&](int idx) {
                if (idx < srcX + w) cols.push_back(idx);
            });
            return cols;
        }
        case 0x19: {
            // 0x411b20: dir->esq, coluna srcX+w-1-idx.
            fxBlocks(w, p, q, phase, [&](int idx) {
                if (idx < srcX + w) cols.push_back(srcX + w - 1 - idx);
            });
            return cols;
        }
        case 0x1a:
        case 0x1b: {
            // 0x411d40 bordas->centro / 0x411ff0 centro->bordas.
            if (p < 1 || q < 1) return cols;
            const int bound = w / 2;
            fxBlocks(bound, p, q, phase, [&](int idx) {
                if (idx >= bound) return;
                if (sub == 0x1a) {
                    cols.push_back(idx);
                    cols.push_back(srcX + w - 1 - idx);
                } else {
                    cols.push_back(bound + idx);
                    cols.push_back(bound - 1 - idx);
                }
            });
            return cols;
        }
        case 0x1f: {
            // 0x4127b0 síncrono, análogo colunar do 0x1e.
            if (q < 1 || phase >= w / 2) return cols;
            for (int idx = 2 * q * phase; idx < 2 * q * phase + q; ++idx) {
                if (idx >= srcX + w) continue;
                cols.push_back(idx);
                cols.push_back(srcX + w - 1 - idx);
            }
            return cols;
        }
        default:
            return cols;
    }
}

int fxPhaseTotal(int sub, int w, int h, int p, int q, int /*srcX*/,
                 int srcY) {
    switch (sub) {
        case 1: return 9;
        case 0x14: case 0x15: case 0x16: case 0x17:
        case 0x18: case 0x19: case 0x1a: case 0x1b:
            if (p < 1 || q < 1) return 0;  // div0 no original
            return fxPhaseCount(p, q);
        case 0x1c:
            if (p < 1 || q < 1) return 0;
            return p / q + (srcY + h) / p - 1;
        case 0x1e: return q < 1 ? 1 : h / 2;
        case 0x1f: return q < 1 ? 1 : w / 2;
        case 0x20: return -1;  // stepper ret: nunca conclui
        default: return 0;
    }
}

void Surface::blit(const Surface& src, int sx, int sy, int sw, int sh,
                   int dx, int dy) {
    for (int row = 0; row < sh; ++row) {
        const int yy = sy + row, ty = dy + row;
        if (yy < 0 || yy >= src.h || ty < 0 || ty >= h) continue;
        for (int col = 0; col < sw; ++col) {
            const int xx = sx + col, tx = dx + col;
            if (xx < 0 || xx >= src.w || tx < 0 || tx >= w) continue;
            const Rgba c = src.px[size_t(yy) * src.w + xx];
            if (c.a != 0) px[size_t(ty) * w + tx] = c;
        }
    }
}

void Surface::blitErase(const Surface& src, int sx, int sy, int sw, int sh,
                        int dx, int dy) {
    for (int row = 0; row < sh; ++row) {
        const int yy = sy + row, ty = dy + row;
        if (yy < 0 || yy >= src.h || ty < 0 || ty >= h) continue;
        for (int col = 0; col < sw; ++col) {
            const int xx = sx + col, tx = dx + col;
            if (xx < 0 || xx >= src.w || tx < 0 || tx >= w) continue;
            px[size_t(ty) * w + tx] = src.px[size_t(yy) * src.w + xx];
        }
    }
}

void Surface::fillRect(int x, int y, int rw, int rh, Rgba c) {
    for (int row = 0; row < rh; ++row)
        for (int col = 0; col < rw; ++col) put(x + col, y + row, c);
}

void Surface::frameRect(int x, int y, int rw, int rh, Rgba c) {
    if (rw <= 0 || rh <= 0) return;
    fillRect(x, y, rw, 1, c);
    fillRect(x, y + rh - 1, rw, 1, c);
    fillRect(x, y, 1, rh, c);
    fillRect(x + rw - 1, y, 1, rh, c);
}

std::shared_ptr<const MrsImage> RenderService::loadMrs(const std::string& name,
                                                       std::string& err) {
    const auto it = images_.find(name);
    if (it != images_.end()) return it->second;
    if (!mrs_) {
        err = "sem container MRS ligado ao renderizador";
        return nullptr;
    }
    auto result = mrs_->loadMrs(name);
    if (!result.ok()) {
        err = result.error->message;
        return nullptr;
    }
    images_[name] = *result.value;
    return *result.value;
}

const Surface* RenderService::spriteSurface(const std::string& name,
                                            std::string& err) {
    const auto it = cache_.find(name);
    if (it != cache_.end()) return &it->second;
    auto img = loadMrs(name, err);
    if (!img) return nullptr;
    Surface surf(img->width, img->height);
    for (size_t i = 0; i < img->pixels.size(); ++i) {
        const auto& pal = img->palette[img->pixels[i]];
        surf.px[i] = {pal[0], pal[1], pal[2], pal[3]};
    }
    return &cache_.emplace(name, std::move(surf)).first->second;
}

void RenderService::invalidate(const std::string& name) {
    cache_.erase(name);
    images_.erase(name);
    if (mrs_) mrs_->invalidate(ResourceKind::Mrs, name);
}

void RenderService::invalidateAll() {
    cache_.clear();
    images_.clear();
    if (mrs_) mrs_->invalidateAll();
}

// Largura de glifo: CreateFontA(16, largura 0, face=NULL,
// FF_ROMAN|VARIABLE_PITCH) no original (0x401b94/0x402577); o mapper
// escolhe fonte estreita — avanço médio medido no Wine ~6,9 px/caixa-
// alta, caixa-alta 12 px (docs/pixel_compare.md seção 8). A fonte
// embutida é condensada com métricas naturais próximas dessas medidas
// (font_data.hpp); avanço é a largura proporcional real, SEM escala
// horizontal sobre o glifo — a escala 13/20 anterior sobre a Liberation
// Sans espremia os traços e fundia letras vizinhas no diálogo
// (reportado jogando).

Rgba RenderService::indexColor(int index) const {
    if (index == 0) return {0, 0, 0, 255};
    if (index == 0xf7) return {0, 0, 0, 0};  // marcador transparente
    if (index >= 1 && index <= 247) {
        const PaletteTable pal = currentPalette();
        const auto& p = pal[size_t(index)];
        return {p[0], p[1], p[2], 255};
    }
    if (paletteValid_ && index > 0 && index < 256) {
        const auto& p = palette_[size_t(index)];
        return {p[0], p[1], p[2], 255};
    }
    // Sem sprite carregado ainda: rampa determinística (modelo).
    const uint8_t v = uint8_t((index * 37) & 0xff);
    return {v, uint8_t((index * 91) & 0xff), uint8_t((index * 53) & 0xff), 255};
}

void RenderService::initPalette() {
    // Paleta logica inicial provada (docs/pixel_compare.md §7):
    // entradas 0..248 identidade R=G=B=indice, 249..255 tabela
    // estatica. Bancos do script nascem zerados no modelo; o boot
    // do MAIN escreve 1..15 e faz fade antes do titulo.
    for (int i = 0; i < 256; ++i) {
        const uint8_t v = uint8_t(i);
        paletteActive_[size_t(i)] = {v, v, v, 255};
    }
    paletteActive_[249] = {0, 0, 255, 255};
    paletteActive_[250] = {255, 0, 0, 255};
    paletteActive_[251] = {255, 0, 255, 255};
    paletteActive_[252] = {0, 255, 0, 255};
    paletteActive_[253] = {0, 255, 255, 255};
    paletteActive_[254] = {255, 255, 0, 255};
    paletteActive_[255] = {255, 255, 255, 255};
    paletteOrigin_ = paletteActive_;
    paletteDest_ = paletteActive_;
}

void RenderService::applyPaletteBank0() {
    // 413430/413260 camada 0: AnimatePalette entradas 1..247 do
    // banco +0xc1c. Entradas 0 e 248..255 ficam como estao.
    finishPaletteFade();
    for (int i = 1; i <= 247; ++i)
        paletteActive_[size_t(i)] = paletteBanks_[0][size_t(i)];
    paletteBlack_ = true;
    for (int i = 1; i <= 247; ++i) {
        const auto& p = paletteActive_[size_t(i)];
        if (p[0] || p[1] || p[2]) { paletteBlack_ = false; break; }
    }
}

void RenderService::startPaletteFade(const PaletteTable& dest, int durMs) {
    // Instaladores 4106f0/4107b0/410810: origem e a paleta ativa
    // corrente (GetPaletteEntries 1..254), destino fica em
    // +0x1c30 e o stepper 40f4f4 interpola 1..247 ate durMs.
    paletteOrigin_ = currentPalette();
    paletteDest_ = dest;
    paletteFadeActive_ = true;
    paletteBlack_ = true;
    for (int i = 1; i <= 247; ++i) {
        const auto& p = paletteDest_[size_t(i)];
        if (p[0] || p[1] || p[2]) { paletteBlack_ = false; break; }
    }
    (void)durMs; // duracao vive em pending_.durMs
}

void RenderService::finishPaletteFade() {
    if (!paletteFadeActive_) return;
    for (int i = 1; i <= 247; ++i)
        paletteActive_[size_t(i)] = paletteDest_[size_t(i)];
    paletteFadeActive_ = false;
    paletteBlack_ = true;
    for (int i = 1; i <= 247; ++i) {
        const auto& e = paletteActive_[size_t(i)];
        if (e[0] || e[1] || e[2]) { paletteBlack_ = false; break; }
    }
}

RenderService::PaletteTable RenderService::currentPalette() const {
    if (!paletteFadeActive_) return paletteActive_;
    PaletteTable out = paletteActive_;
    const int64_t elapsed = virtualNowMs_ - pending_.startMs;
    if (pending_.durMs <= 0 || elapsed >= pending_.durMs) {
        for (int i = 1; i <= 247; ++i)
            out[size_t(i)] = paletteDest_[size_t(i)];
        return out;
    }
    if (elapsed <= 0) {
        for (int i = 1; i <= 247; ++i)
            out[size_t(i)] = paletteOrigin_[size_t(i)];
        return out;
    }
    for (int i = 1; i <= 247; ++i) {
        for (int c = 0; c < 3; ++c) {
            const int src = paletteOrigin_[size_t(i)][size_t(c)];
            const int dst = paletteDest_[size_t(i)][size_t(c)];
            int v = src + int((int64_t(dst - src) * elapsed) /
                              pending_.durMs);
            if (v < 0) v = 0;
            if (v > 255) v = 255;
            out[size_t(i)][size_t(c)] = uint8_t(v);
        }
        out[size_t(i)][3] = 255;
    }
    return out;
}

bool RenderService::drawFxSlice(const MrsFxRecord& rec, int step) {
    if (!fxImage_ || rec.lut.empty()) return false;
    std::string err;
    const Surface* surf = spriteSurface(fxName_, err);
    if (!surf || surf->w <= 0) return false;
    const int idx = ((step % 16) + 16) % 16;
    // LUT[step] não é offset em pixels: é índice de célula de 8 px.
    // O loader FUN_00402960 converte v em offset do bitmap com
    // off=(v/(W/2))*W+(v%(W/2))*8. Em AG020A (240x64, fatia 80x64)
    // v=0/10/20 são os três frames do rosto em x=0/80/160; tratar v
    // como pixel deslocava a fatia 10/20 px e o rosto "dançava".
    const int v = rec.lut[size_t(idx)];
    const int half = surf->w / 2;
    if (half <= 0) return false;
    const int slice = (v / half) * surf->w + (v % half) * 8;
    const int sx = slice % surf->w;
    const int sy = slice / surf->w;
    const int sw = rec.wUnits * 8;
    const int sh = rec.h;
    // O blit original (0x4108b0) escreve os índices da fatia na
    // superfície 0 sem índice transparente: índice 0 é o contorno
    // preto (marcador 0xf7 volta a 0, como na cópia de grupo).
    // Pular alfa 0 aqui deixava a pálpebra da piscada sobre o olho
    // ao reabrir: o contorno preto nunca voltava (olho "bugado"
    // reportado, 132 px em AG020A).
    for (int row = 0; row < sh; ++row) {
        const int yy = sy + row, ty = rec.y + row;
        if (yy < 0 || yy >= fxImage_->height || ty < 0 || ty >= kGameH)
            continue;
        for (int col = 0; col < sw; ++col) {
            const int xx = sx + col, tx = rec.x + col;
            if (xx < 0 || xx >= fxImage_->width || tx < 0 || tx >= kGameW)
                continue;
            const uint8_t v = fxImage_->pixels[size_t(yy) * fxImage_->width + xx];
            if (v == 0) {
                screen_.put(tx, ty, {0, 0, 0, 255});
            } else if (yy < surf->h && xx < surf->w) {
                const Rgba c = surf->px[size_t(yy) * surf->w + xx];
                if (c.a != 0) screen_.put(tx, ty, c);
            }
            screenIdx_[size_t(ty) * kGameW + tx] = v;
        }
    }
    return true;
}

bool RenderService::setFxRecordEnabled(size_t i, bool enable) {
    if (!fxImage_ || i >= fxImage_->fx.size() || i >= fxRuntime_.size())
        return false;
    const auto& rec = fxImage_->fx[i];
    auto& rt = fxRuntime_[i];
    if (enable) {
        rt.enabled = true;
        rt.step = rec.stepLimit > 0 ? rec.stepLimit - 1 : 0;
        rt.delay = 0;
        return false;
    }
    const bool was = rt.enabled;
    rt.enabled = false;
    if (was && !rec.intersect) return drawFxSlice(rec, 0);
    return false;
}

int RenderService::textWidth(const std::string& text) const {
    int width = 0;
    for (unsigned char c : text) {
        if (c == ' ') width += kSpaceAdvance;
        else if (c >= 32 && c < 127) width += kFontAdvance[c - 32];
        else if (c >= kFontLatin1First)
            width += kFontLatin1Advance[c - kFontLatin1First];
        else width += kFontHeight / 2;
    }
    return width;
}

void RenderService::drawTextRun(const std::string& text, int& cx, int cy,
                                Rgba color, int paletteIndex) {
    auto putInk = [&](int x, int y) {
        screen_.put(x, y, color);
        if (x >= 0 && x < kGameW && y >= 0 && y < kGameH)
            screenIdx_[size_t(y) * kGameW + x] = uint8_t(paletteIndex);
    };
    for (unsigned char c : text) {
        if (c >= kFontLatin1First) {
            // Latin-1 (traducao PT-BR, secao 46): celula de 24
            // linhas com topo em cy-4 para o acento de maiuscula
            // caber sem deslocar a baseline.
            const auto& glyph = kFontLatin1Glyphs[c - kFontLatin1First];
            for (int row = 0; row < kFontLatin1GlyphH; ++row) {
                const uint16_t bits = glyph[row];
                if (!bits) continue;
                for (int col = 0; col < kFontGlyphW; ++col) {
                    const int sy = kFontLatin1Top + row;
                    const int dy = compactText_
                        ? (sy >= 0 ? sy * 16 / 20 : -((-sy) * 16 / 20) - 1)
                        : sy;
                    if (bits & (1u << (15 - col)) &&
                        cx + col >= textClipX0_ && cx + col < textClipX1_ &&
                        cy + dy >= textClipY0_ && cy + dy < textClipY1_)
                        putInk(cx + col, cy + dy);
                }
            }
            cx += kFontLatin1Advance[c - kFontLatin1First];
            continue;
        }
        if (c == ' ') { cx += kSpaceAdvance; continue; }
        if (c < 32 || c >= 127) {
            cx += kFontHeight / 2;
            continue;
        }
        const auto& glyph = kFontGlyphs[c - 32];
        const int advance = kFontAdvance[c - 32];
        // Glifo desenhado 1:1 (sem escala horizontal): tinta pode
        // passar 1 px do avanço em glifos como 'f'/'j', como no
        // TextOutA proporcional do original.
        for (int row = 0; row < kFontGlyphH; ++row) {
            const uint16_t bits = glyph[row];
            if (!bits) continue;
            for (int col = 0; col < kFontGlyphW; ++col) {
                const int dy = compactText_ ? row * 16 / 20 : row;
                if (bits & (1u << (15 - col)) &&
                    cx + col >= textClipX0_ && cx + col < textClipX1_ &&
                    cy + dy >= textClipY0_ && cy + dy < textClipY1_)
                    putInk(cx + col, cy + dy);
            }
        }
        cx += advance;
    }
}

void RenderService::drawLanguageSelector(
        const std::vector<std::string>& labels, int selected) {
    // Tela do port, antes do boot da VM (seção 47): fundo escuro e
    // painel simples, sem fingir ser tela do script original.
    screen_.clear({18, 20, 28, 255});
    std::fill(screenIdx_.begin(), screenIdx_.end(), 255);
    screen_.fillRect(120, 28, 400, 344, {32, 36, 48, 255});
    screen_.frameRect(120, 28, 400, 344, {214, 178, 106, 255});
    screen_.frameRect(124, 32, 392, 336, {96, 104, 128, 255});
    auto centered = [&](const std::string& text, int cy, Rgba color) {
        int cx = (kGameW - textWidth(text)) / 2;
        drawTextRun(text, cx, cy, color);
    };
    centered("TrueLove", 64, {255, 236, 190, 255});
    centered("Choose language / Escolha o idioma", 92,
             {220, 226, 238, 255});
    for (size_t i = 0; i < labels.size(); ++i) {
        const int y = 138 + int(i) * 54;
        const bool sel = int(i) == selected;
        screen_.fillRect(170, y, 300, 40,
                         sel ? Rgba{112, 78, 36, 255}
                             : Rgba{24, 28, 40, 255});
        screen_.frameRect(170, y, 300, 40,
                          sel ? Rgba{255, 214, 130, 255}
                              : Rgba{110, 118, 140, 255});
        centered(labels[i], y + 10,
                 sel ? Rgba{255, 248, 230, 255}
                     : Rgba{226, 231, 240, 255});
    }
    centered("D-pad/setas escolhem - X/Enter confirma", 302,
             {168, 176, 192, 255});
    // Credito discreto do port no rodape do seletor (sem tela de
    // introducao separada, sem atrasar a abertura).
    centered("Linux port by Percio Castelo", 326,
             {140, 148, 168, 255});
    centered("github.com/sr00t3d/truelove-linux-port", 346,
             {140, 148, 168, 255});
}

std::vector<std::string> RenderService::drawWinctx(
        const std::vector<uint8_t>& body, int cursorX, int cursorY,
        bool phone, const ScriptVM* vm) {
    // Mini-ISA FUN_00407bc0 no que o pseudo prova. Cursor inicial: para
    // 0x71 é (x, y-2) registado pela VM; para 0x70 o pseudo não fixa o
    // cursor (vem do estado da janela), e o host passa o recuo da caixa
    // de diálogo — modelo documentado. [0xc]=16 (font_data.hpp).
    std::vector<std::string> log;
    if (phone) pendingWinctxBody_.clear();
    // Quem fala: pre-varredura do corpo. Com 0x04, o id decide
    // (0=protagonista). Sem 0x04, continuacao de fala (aspas no
    // texto) herda o falante anterior; narracao/prompt sem aspas
    // volta ao branco. Pagina pendente herda sempre.
    {
        bool hasSpeaker = false;
        std::string plain;
        bool tm = false;
        for (size_t j = 0; j < body.size(); ++j) {
            const uint8_t b = body[j];
            if (tm) {
                if (b == 0x00) tm = false;
                else plain.push_back(char(b));
            } else if (b == 0xff) tm = true;
            else if (b == 0x04 && j + 1 < body.size()) { hasSpeaker = true; ++j; }
            else if (b == 0x01 || b == 0x07 || b == 0x08 || b == 0x0b ||
                     b == 0x0c) ++j;
            else if (b == 0x09 || b == 0x0a) j += 3;
        }
        if (!phone) {
            protagonistText_ = false;
        } else if (!hasSpeaker && !keepSpeakerOnce_) {
            const size_t first = plain.find_first_not_of(' ');
            const size_t last = plain.find_last_not_of(' ');
            const bool continuation =
                plain.find('"') != std::string::npos &&
                ((first != std::string::npos &&
                  plain[first] >= 'a' && plain[first] <= 'z') ||
                 (last != std::string::npos && plain[last] == '"') ||
                 (!plain.empty() && plain[0] == ' '));
            if (!continuation) {
                protagonistText_ = false;
                speakerId_ = -1;
            }
        }
        keepSpeakerOnce_ = false;
    }
    // Recorte: texto phone nao vaza da caixa de dialogo; escolha
    // dentro da caixa nao vaza da moldura inferior.
    textClipX0_ = 0; textClipY0_ = 0;
    textClipX1_ = kGameW; textClipY1_ = kGameH;
    if (phone) {
        textClipX0_ = 20; textClipY0_ = 330;
        textClipX1_ = 508; textClipY1_ = 390;
    } else if (cursorY >= 320) {
        textClipX0_ = 16; textClipY0_ = 320;
        textClipX1_ = 512; textClipY1_ = 392;
        // Escolhas tem passo de 16 px no script; a fonte D tem
        // celula de 20 e o descendente invadia a linha seguinte.
        // Compactar so a vertical da escolha (20->16) alinha as
        // linhas sem mexer na area clicavel.
        compactText_ = true;
    }
    auto textColor = [&]() {
        return phone && protagonistText_ ? kProtagonistColor : kTextColor;
    };
    int cx = cursorX, cy = cursorY;
    const int homeX = cursorX;
    const int rightLimit = phone ? 16 + 496 - 8 : kGameW;
    const int bottomLimit = phone ? 328 + 64 - 4 : kGameH;
    size_t i = 0;
    bool textMode = false;
    std::string drawn;
    auto newline = [&]() -> bool {
        cx = homeX;
        cy += kFontHeight + 4;  // [0xc]+4 (FUN_00408a00)
        return cy + 2 + kFontHeight < bottomLimit;
    };
    // Palavra do modo texto (FUN_00407bc0, laço +0xa0=1): mede,
    // quebra de linha no phone se não couber e desenha em
    // cursor+(phone?1:0,+2). Retorna false se a página encheu
    // (o original espera clique e retoma a palavra; o host
    // desenha o corpo inteiro no registo, modelo existente).
    auto drawWord = [&](const std::string& rawWord,
                        const std::vector<uint8_t>& suffix) -> bool {
        const std::string word = normalizeWord(rawWord, portuguese_);
        const int width = textWidth(word);
        if (phone && rightLimit <= cx + width) {
            if (!newline()) {
                pendingWinctxBody_.clear();
                pendingWinctxBody_.push_back(0xff);
                pendingWinctxBody_.insert(pendingWinctxBody_.end(),
                                          word.begin(), word.end());
                pendingWinctxBody_.insert(pendingWinctxBody_.end(),
                                          suffix.begin(), suffix.end());
                return false;
            }
        }
        int tx = cx + (phone ? 1 : 0);
        drawTextRun(word, tx, cy + 2, textColor(),
                            phone && protagonistText_ ? 255 : 15);
        cx += width;
        drawn += word;
        return true;
    };
    // Valor interpolado (mini-ISA 0x09/0x0a/0x0c): o pseudo monta
    // uma string temporária (+0x84) e a roda pelo MESMO laço de
    // texto (+0xa0=1, +0x94=1), restaurando a continuação do corpo
    // ao fim. Espaços avançam [0xc]/2 e hífen fecha a palavra,
    // como num segmento FF...00 qualquer.
    auto drawStreamValue = [&](const std::string& value) -> bool {
        size_t j = 0;
        while (j < value.size()) {
            if (value[j] == ' ') {
                // Padding de nome interpolado nao vira buraco:
                // espaco no fim do valor ou repetido e ignorado.
                const bool trailing =
                    value.find_first_not_of(' ', j) == std::string::npos;
                if (!trailing && cx > homeX &&
                    (drawn.empty() || drawn.back() != ' ')) {
                    cx += kSpaceAdvance;
                    drawn.push_back(' ');
                }
                ++j;
                continue;
            }
            std::string word;
            while (j < value.size() && value[j] != ' ') {
                word.push_back(value[j++]);
                if (word.back() == '-') break;
            }
            std::vector<uint8_t> suffix(value.begin() + j, value.end());
            suffix.push_back(0x00);
            suffix.insert(suffix.end(), body.begin() + i, body.end());
            if (!drawWord(word, suffix)) return false;
        }
        return true;
    };
    while (i < body.size()) {
        const uint8_t op = body[i];
        if (!textMode) {
            if (op == 0x00) break;                 // fim: janela inativa
            if (op == 0xff) { textMode = true; ++i; continue; }
            if (op == 0x0d) { cx = homeX; ++i; continue; }  // cursor x = [0xb4]
            if (op == 0x06) {
                // 0x06 inicial do corpo de fala (03 04 id 06 0d ff):
                // o cursor do host ja esta na primeira linha da
                // caixa; avancar aqui deixava uma linha por pagina
                // e jogava resto minusculo para a pagina seguinte.
                if (phone && drawn.empty() && cy == cursorY) {
                    cx = homeX;
                    ++i;
                    continue;
                }
                if (!newline()) {
                    if (phone)
                        pendingWinctxBody_.assign(body.begin() + i + 1,
                                                  body.end());
                    break;
                }
                ++i; continue;
            }
            if (op == 0x0e) {  // texto imediato até 0x00
                ++i;
                std::string run;
                while (i < body.size() && body[i] != 0x00) {
                    if (body[i] == 0x0a && i + 3 < body.size()) {
                        // 0x0a + índice + 2 bytes de formato: valor VAR
                        const int idx = body[i + 1];
                        if (vm && idx < int(vm->vars().size()))
                            run += std::to_string(vm->vars()[idx]);
                        i += 4;
                    } else {
                        run.push_back(char(body[i++]));
                    }
                }
                if (i < body.size()) ++i;  // consome o 0x00
                run = normalizeWord(run, portuguese_);
                int tx = cx + (phone ? 1 : 0);
                drawTextRun(run, tx, cy + 2, textColor(),
                            phone && protagonistText_ ? 255 : 15);
                cx += textWidth(run);
                drawn += run;
                continue;
            }
            if (op == 0x09 || op == 0x0a) {  // STAT/VAR formatado
                if (i + 3 >= body.size()) break;
                const int idx = body[i + 1];
                std::string value;
                if (vm) {
                    if (op == 0x09 && idx < int(vm->stats().size()))
                        value = std::to_string(vm->stats()[idx]);
                    if (op == 0x0a && idx < int(vm->vars().size()))
                        value = std::to_string(vm->vars()[idx]);
                }
                i += 4;
                if (!drawStreamValue(value)) break;
                continue;
            }
            if (op == 0x0c) {  // char único de VAR
                if (i + 1 >= body.size()) break;
                const int idx = body[i + 1];
                std::string value;
                // FUN_00407bc0 case 0x0c: guarda (char)uVar6, o byte
                // BAIXO da word VAR, como string de 1 char. A tela de
                // nome guarda ' P' (0x2050) em VAR[247]; exigir a word
                // inteira imprimível apagava a letra (bug).
                if (vm && idx < int(vm->vars().size())) {
                    const uint8_t c = uint8_t(vm->vars()[idx] & 0xff);
                    if ((c >= 32 && c < 127) || c >= kFontLatin1First)
                        value.push_back(char(c));
                }
                i += 2;
                // Tela de nome: o script redesenha cada letra em
                // celula fixa de 8 px (cursor 232+8n, corpo
                // 01 00 0c f7). Com a fonte D (avancos 5..14), a
                // letra estreita encostada a esquerda da celula
                // abre vao antes da seguinte (PERCI O: I avanca 5,
                // tinta 2 px). Centralizar a TINTA na celula
                // equilibra os vaos sem tocar cursor/underscore/
                // GO BACK nem o nome interpolado no dialogo
                // (phone=1, VAR[141..148], caminho normal).
                if (!phone && idx == 247 && value.size() == 1) {
                    const auto& glyph = kFontGlyphs[value[0] - 32];
                    int inkMin = kFontGlyphW, inkMax = -1;
                    for (int row = 0; row < kFontGlyphH; ++row)
                        for (int col = 0; col < kFontGlyphW; ++col)
                            if (glyph[row] & (1u << (15 - col))) {
                                if (col < inkMin) inkMin = col;
                                if (col > inkMax) inkMax = col;
                            }
                    int tx = cx;
                    if (inkMax >= inkMin) {
                        const int inkW = inkMax - inkMin + 1;
                        int pad = (9 - inkW) / 2;
                        if (pad < 0) pad = 0;
                        tx = cx + pad - inkMin;
                    }
                    drawTextRun(value, tx, cy + 2, kTextColor, 15);
                    cx += 8;
                    drawn += value;
                    continue;
                }
                if (!drawStreamValue(value)) break;
                continue;
            }
            if (op == 0x07 || op == 0x08) {  // FX record enable/disable
                if (i + 1 >= body.size()) break;
                const bool drawn = setFxRecordEnabled(body[i + 1], op == 0x07);
                log.push_back("RENDER winctx_fx op=" + num(op) +
                              " record=" + num(body[i + 1]) +
                              " enabled=" + num(op == 0x07 ? 1 : 0) +
                              " base_redesenhada=" + num(drawn ? 1 : 0));
                i += 2;
                continue;
            }
            if (op == 0x04) {  // id de quem fala (0=protagonista)
                if (i + 1 >= body.size()) break;
                speakerId_ = body[i + 1];
                protagonistText_ = phone && speakerId_ == 0;
                i += 2;
                continue;
            }
            if (op == 0x01) { i += 2; continue; }  // +arg, callee sem pseudo
            if (op == 0x0b) { i += 2; continue; }  // troca de slot WINCTX
            if (op == 0x03) {
                // FUN_00408730: cursor volta ao home e o retângulo
                // interno da janela (x+16, y+10, w-32, h-20 de
                // FUN_00407740) é preenchido com WINCTX+0x6c.
                // Sem isto o texto de modo da CG ROOM desenhava
                // sobre o prompt anterior (sobreposição ilegível).
                // Gates +0x70/+0x28/+0x2c não são
                // aplicados: os defaults do port para enable/drawn
                // não são provados e bloqueariam a limpeza real.
                cx = homeX;
                cy = cursorY;
                if (phone) {
                    std::array<int, 4> rect = windowRect_;
                    int color = 0;
                    if (vm) {
                        const auto& wr = vm->windowRects()[vm->activeWindow()];
                        if (wr[2] > 32 && wr[3] > 20)
                            rect = {wr[0], wr[1], wr[2], wr[3]};
                        color = vm->windowColorTimers()[vm->activeWindow()];
                    }
                    if (rect[2] <= 32 || rect[3] <= 20)
                        rect = {8, 320, 512, 80};
                    const int ix = rect[0] + 16, iy = rect[1] + 10;
                    const int iw = rect[2] - 32, ih = rect[3] - 20;
                    // Fundo da caixa e preto (indice 0), como no
                    // original: a cor configurada pelo 0x75 no
                    // dialogo e 15 (branco da paleta) e preencher
                    // com ela deixava texto branco sobre branco na
                    // primeira pagina de cada dialogo (regressao da
                    // secao 43, vista ao integrar o PT-BR na secao
                    // 46; no fluxo CG a cor e 0xf7, que ja caia em
                    // preto). A cor configurada segue no log.
                    screen_.fillRect(ix, iy, iw, ih, Rgba{0, 0, 0, 255});
                    const uint8_t idx = 0;
                    for (int yy = iy; yy < iy + ih; ++yy)
                        for (int xx = ix; xx < ix + iw; ++xx)
                            if (xx >= 0 && xx < kGameW && yy >= 0 && yy < kGameH)
                                screenIdx_[size_t(yy) * kGameW + xx] = idx;
                    log.push_back("RENDER winctx_clear op=3 rect=" +
                                  num(ix) + "," + num(iy) + "," + num(iw) +
                                  "," + num(ih) + " cor=" + num(color));
                } else {
                    log.push_back("RENDER winctx_ctl op=3 (fora do phone; sem rect conhecido)");
                }
                ++i;
                continue;
            }
            // 0x02/0x05/0x0f: flush/página (callees sem pseudo);
            // registados, sem pixel inventado.
            if (op == 0x02 || op == 0x05 || op == 0x0f) {
                log.push_back("RENDER winctx_ctl op=" + num(op) +
                              " (flush/página sem pseudo; sem pixel)");
                ++i;
                continue;
            }
            ++i;  // byte desconhecido: o pseudo cai na checagem de restante
            continue;
        }
        // Modo texto: palavras separadas por espaço/hífen, medidas e
        // desenhadas em cursor+(phone?1:0,+2); quebra só no phone.
        // O 0x00 encerra só o SEGMENTO de texto: com +0x94=0 o
        // pseudo avança o terminador, põe +0xa0=0 e volta à
        // mini-ISA — é assim que o diálogo interpola o nome do
        // jogador (FF "my name is " 00, 0x0c VAR[141..148],
        // FF ". I am..." 00). Parar aqui apagava o nome e o
        // resto da frase (bug reportado).
        if (op == 0x00) { textMode = false; ++i; continue; }
        if (op == ' ') {
            // Espacos repetidos/de padding colapsam; espaco antes
            // de pontuacao ou no inicio da linha nao avanca
            // ("Bem ,Bem", "[emprestar     ]", fim de frase com
            // padding antes das aspas).
            size_t j = i;
            while (j < body.size() && body[j] == ' ') ++j;
            std::string next;
            if (j < body.size() && body[j] != 0x00)
                next.push_back(char(body[j]));
            if (cx > homeX && !startsWithPunctuation(next) &&
                (drawn.empty() || drawn.back() != ' ')) {
                cx += kSpaceAdvance;
                drawn.push_back(' ');
            }
            i = j;
            continue;
        }
        std::string word;
        while (i < body.size() && body[i] != 0x00 && body[i] != ' ') {
            word.push_back(char(body[i++]));
            if (word.back() == '-') break;  // hífen fecha a palavra
            if (word.size() >= 255) break;
        }
        if (!drawWord(word, std::vector<uint8_t>(body.begin() + i,
                                                 body.end())))
            break;  // página cheia: resto fica pendente p/ o clique
    }
    if (!drawn.empty()) {
        ++stats_.textsDrawn;
        std::string flat;
        for (unsigned char c : drawn) {
            if (c == ' ') flat += '_';
            else if (c >= 127) {  // Latin-1 no log como \xNN (ASCII)
                char buf[5];
                std::snprintf(buf, sizeof buf, "\\x%02x", c);
                flat += buf;
            } else flat += char(c);
        }
        log.push_back("RENDER text phone=" + num(phone ? 1 : 0) +
                      " xy=" + num(cursorX) + "," + num(cursorY) +
                      " speaker=" + num(speakerId_) +
                      " protagonista=" +
                      num(phone && protagonistText_ ? 1 : 0) +
                      " text=" + flat);
    }
    textClipX0_ = 0; textClipY0_ = 0;
    textClipX1_ = kGameW; textClipY1_ = kGameH;
    compactText_ = false;
    return log;
}

std::vector<std::string> RenderService::advancePendingWinctxPage(
        const ScriptVM* vm) {
    if (pendingWinctxBody_.empty()) return {};
    std::vector<uint8_t> body = std::move(pendingWinctxBody_);
    pendingWinctxBody_.clear();
    screen_.fillRect(20, 332, 488, 56, Rgba{0, 0, 0, 255});
    for (int yy = 332; yy < 332 + 56; ++yy)
        for (int xx = 20; xx < 20 + 488; ++xx)
            if (xx >= 0 && xx < kGameW && yy >= 0 && yy < kGameH)
                screenIdx_[size_t(yy) * kGameW + xx] = 0;
    std::vector<std::string> log{"RENDER winctx_page_continue"};
    keepSpeakerOnce_ = true;
    auto lines = drawWinctx(body, 24, 336, true, vm);
    log.insert(log.end(), lines.begin(), lines.end());
    return log;
}

Surface& RenderService::surfaceByIndex(int i) {
    switch (i) {
        case 0: return screen_;
        case 2: return backbuffer_;
        case 3: return surf3_;
        case 4: return surf4_;
        default: return staging_;  // 1 e fora da faixa
    }
}
std::vector<uint8_t>& RenderService::idxByIndex(int i) {
    switch (i) {
        case 0: return screenIdx_;
        case 2: return idx2_;
        case 3: return idx3_;
        case 4: return idx4_;
        default: return stagingIdx_;
    }
}

std::vector<std::string> RenderService::apply(const RenderRequest& req,
                                              const ScriptVM* vm) {
    (void)vm;
    std::vector<std::string> log;
    ++stats_.requests;
    // No original a VM fica congelada ate o stepper de paleta
    // concluir; qualquer pedido seguinte ja e depois do fade.
    // O inspetor nao congela: finalizar aqui mantem a captura
    // seguinte no estado final, sem inventar passo novo.
    if (req.kind != RenderKind::FadeCtrl &&
        req.kind != RenderKind::PaletteFadeBlack &&
        req.kind != RenderKind::RefreshDisplay)
        finishPaletteFade();
    // Idem stepper 0x36 (secao 64): no host interativo a VM esta
    // congelada durante o efeito e nenhum pedido novo chega; no
    // host scripted/headless, o pedido seguinte ja e depois do
    // efeito, entao finalizar aqui mantem o resultado final
    // deterministico e byte-identico ao de antes da animacao.
    finishPendingFx();
    switch (req.kind) {
        case RenderKind::ClearScreens:
            clearPendingWinctxPage();
            staging_.clear();
            std::fill(stagingIdx_.begin(), stagingIdx_.end(), 0);
            screen_.clear({0, 0, 0, 255});
            sceneSprite_.clear();
            std::fill(screenIdx_.begin(), screenIdx_.end(), 0);
            ++stats_.clears;
            log.push_back("RENDER clear");
            break;
        case RenderKind::ShowBg:
            bgVisible_ = req.mode != 0;
            log.push_back("RENDER show_bg=" + num(bgVisible_ ? 1 : 0));
            break;
        case RenderKind::PaletteFadeBlack: {
            // 0x32 (40aee0): apaga a paleta ativa 1..254 na hora
            // (AnimatePalette) e chama 4106f0(v=1): fade-in de
            // 533 ms do preto para o banco 0. Nao e fade-out:
            // no amanhecer e ele que traz o quarto quente de
            // volta depois do sono (secao 60).
            for (int i = 1; i <= 254; ++i)
                paletteActive_[size_t(i)] = {0, 0, 0, 255};
            startPaletteFade(paletteBanks_[0], 533);
            paletteBlack_ = true;
            installPending(0x32);
            pending_.durMs = 533;
            log.push_back("RENDER palette_fade_black (preto imediato; "
                          "fade-in 533 ms para o banco 0)");
            break;
        }
        case RenderKind::RefreshDisplay: {
            // 0x35 chama o mesmo 4107b0 do 0x32 (destino preto,
            // 533 ms); o stepper so difere ao concluir (+0x1824=1).
            PaletteTable dest = paletteActive_;
            for (int i = 1; i <= 254; ++i)
                dest[size_t(i)] = {0, 0, 0, 255};
            startPaletteFade(dest, 533);
            installPending(0x35);
            pending_.durMs = 533;
            log.push_back("RENDER refresh");
            break;
        }
        case RenderKind::SpriteLoad: {
            clearPendingWinctxPage();
            std::string err;
            const Surface* surf = spriteSurface(req.name, err);
            if (!surf) {
                ++stats_.spriteFailures;
                stats_.lastError = err;
                log.push_back("RENDER sprite_fail name=" + req.name +
                              " erro=" + err);
                break;
            }
            auto img = loadMrs(req.name, err);
            if (img) {
                // Loader 413260: paleta do MRS vai para o banco da
                // camada (flags&1: +0xc1c/+0x101c); camada 0 aplica
                // 1..247 na paleta ativa, camada 1 (staging) nao.
                // E por isso que MG012 na staging nao apaga o tom
                // de noite que o script poe no banco 0 (secao 60).
                palette_ = img->palette;
                paletteValid_ = true;
                const int layer = req.flags & 1;
                paletteBanks_[size_t(layer)] = img->palette;
                paletteBankValid_[size_t(layer)] = true;
                if (layer == 0) applyPaletteBank0();
            }
            int dx = req.x, dy = req.y;
            if (!(req.flags & 2) && img) {  // origem f1/f2 (FUN_00402e80)
                dx += img->originX;
                dy += img->originY;
            }
            Surface& target = (req.flags & 1) ? staging_ : screen_;
            // O decoder escreve o bitmap inteiro, marcador transparente
            // incluído: o sprite novo apaga o anterior na sua área.
            target.blitErase(*surf, 0, 0, surf->w, surf->h, dx, dy);
            if (img) {
                auto& tidx = idxByIndex(req.flags & 1);
                for (int row = 0; row < surf->h; ++row) {
                    const int ty = dy + row;
                    if (ty < 0 || ty >= kGameH) continue;
                    for (int col = 0; col < surf->w; ++col) {
                        const int tx = dx + col;
                        if (tx < 0 || tx >= kGameW) continue;
                        tidx[size_t(ty) * kGameW + tx] =
                            img->pixels[size_t(row) * surf->w + col];
                    }
                }
            }
            ++stats_.spriteLoads;
            lastSprite_ = req.name;
            // Rastreio de cena p/ placas em perspectiva: fundo
            // MG* ou CG com placa, 640x400 em xy=0,0 nos fluxos
            // reais; busto de personagem tambem e 640x400
            // (JG010 na galeria) e nao pode apagar a cena.
            // Sondas de pixel confirmam na tela corrente.
            if (surf->w == kGameW && surf->h == kGameH &&
                (req.name.rfind("MG", 0) == 0 || req.name == "CG050" ||
                 req.name == "BG060"))
                sceneSprite_ = req.name;
            log.push_back("RENDER sprite name=" + req.name +
                          " camada=" + num(req.flags & 1) +
                          " xy=" + num(dx) + "," + num(dy) +
                          " tamanho=" + num(surf->w) + "x" + num(surf->h));
            break;
        }
        case RenderKind::DisplayGroup: {
            const int sx = req.ops[0], sy = req.ops[1];
            const int sw = req.ops[2], sh = req.ops[3];
            const int dx = req.ops[4], dy = req.ops[5];
            const int sub = req.mode;
            // Rastreio para a sobreposicao de graficos pt-br: qual
            // painel do atlas WINDOW foi copiado para a tela e quais
            // variantes da caixa de data (mes/semana/periodo) estao
            // valendo. O desenho so acontece com sonda de pixel.
            if (req.b4 == 0 && sub == 2) {
                panelSrcX_ = sx;
                panelSrcY_ = sy;
            }
            if (req.b4 == 0 && dx == 544 && dy == 328) {
                dateMonthSrcX_ = sx;
                dateMonthSrcY_ = sy;
            }
            if (req.b4 == 0 && dx == 600 && dy == 328) {
                dateWeekdaySrcX_ = sx;
                dateWeekdaySrcY_ = sy;
            }
            if (req.b4 == 0 && dx == 536 && dy == 352) {
                datePeriodSrcX_ = sx;
                datePeriodSrcY_ = sy;
            }
            // b3=superfície origem, b4=superfície destino
            // (instalador 0x410c70). Ignorar b3 copiava sempre da
            // staging: na MUSIC ROOM o efeito sub 0x16 é 2->0 e a
            // staging tinha o atlas CDPLAY2 (retângulo branco).
            Surface* dstSurf = &surfaceByIndex(req.b4);
            auto* dstIdx = &idxByIndex(req.b4);
            // Origem=destino: copia de um retrato, sem borrar.
            Surface srcSnap;
            std::vector<uint8_t> idxSnap;
            Surface* srcSurf = &surfaceByIndex(req.b3);
            auto* srcIdx = &idxByIndex(req.b3);
            if (srcSurf == dstSurf) {
                srcSnap = *srcSurf;
                idxSnap = *srcIdx;
                srcSurf = &srcSnap;
                srcIdx = &idxSnap;
            }
            const bool isStepper =
                sub == 1 || (sub >= 0x14 && sub <= 0x20 && sub != 0x1d);
            if (isStepper) {
                // Instalador 0x410c70: VM congelada em op=0x36 até o
                // stepper concluir uma fase por tick (delay s3*17 ms
                // busy-wait por fase = s3 ticks extra no modelo).
                // Secao 64: nada e copiado na instalacao; o tick
                // copia fase a fase da fotografia da origem, e o
                // host scripted finaliza no passo/pedido seguinte.
                installPending(0x36);
                const int pp = sub == 1 ? 0 : (req.extra[0] + 1) % 640;
                const int qq = sub == 1 ? 0 : req.extra[1] % 640;
                pending_.total = fxPhaseTotal(sub, sw, sh, pp, qq, sx, sy);
                pending_.delayTicks = sub == 1 ? 0 : req.extra[2];
                pending_.fxActive = true;
                pending_.fxSub = sub;
                pending_.fxB2 = req.b2;
                pending_.fxB3 = req.b3;
                pending_.fxB4 = req.b4;
                pending_.fxSx = sx; pending_.fxSy = sy;
                pending_.fxSw = sw; pending_.fxSh = sh;
                pending_.fxDx = dx; pending_.fxDy = dy;
                pending_.fxP = pp; pending_.fxQ = qq;
                pending_.fxTransp = (sub == 1 && req.b2 == 0x10) ? 0xff
                                    : req.b2 == 0 ? 0xf7 : req.b2;
                pending_.fxSrcSnap = *srcSurf;
                pending_.fxSrcIdxSnap = *srcIdx;
                pending_.fxDstSnap = *dstSurf;
                pending_.fxDstIdxSnap = *dstIdx;
            }
            const bool stepperNovo = sub == 1 || sub == 0x14 ||
                sub == 0x15 || sub == 0x18 || sub == 0x19 ||
                sub == 0x1a || sub == 0x1b || sub == 0x1c ||
                sub == 0x1e || sub == 0x1f || sub == 0x20;
            if (stepperNovo) {
                // Geometria do stepper (secao 8) animada por fase no
                // tick (secao 64); aqui so o log historico, com a
                // mesma contagem de linhas/colunas da uniao.
                // Transparente do instalador: b2==0 -> 0xf7; sub 1
                // com b2=0x10 -> 0xff (copia sempre). 0x20 nunca
                // copia (ret puro) e nunca conclui no tick.
                const int pp = sub == 1 ? 0 : (req.extra[0] + 1) % 640;
                const int qq = sub == 1 ? 0 : req.extra[1] % 640;
                const int transp = (sub == 1 && req.b2 == 0x10) ? 0xff
                                   : req.b2 == 0 ? 0xf7 : req.b2;
                const int total = fxPhaseTotal(sub, sw, sh, pp, qq, sx, sy);
                int copiados = 0;
                if (sub != 0x20) {
                    for (int ph = 0; ph < total; ++ph) {
                        copiados += int(fxPhaseRows(sub, sh, pp, qq, ph,
                                                    sy).size());
                        copiados += int(fxPhaseCols(sub, sw, pp, qq, ph,
                                                    sx).size());
                    }
                }
                const char* forma =
                    sub == 1 ? "interlace-8-linhas" :
                    sub == 0x14 ? "linhas-cima-baixo" :
                    sub == 0x15 ? "linhas-baixo-cima" :
                    sub == 0x18 ? "colunas-esq-dir" :
                    sub == 0x19 ? "colunas-dir-esq" :
                    sub == 0x1a ? "colunas-bordas-centro" :
                    sub == 0x1b ? "colunas-centro-bordas" :
                    sub == 0x1c ? "linhas-progressivo" :
                    sub == 0x1e ? "linhas-bordas-sincrono" :
                    sub == 0x1f ? "colunas-bordas-sincrono" :
                                  "nunca-conclui-ret";
                log.push_back("RENDER group_fx sub=" + num(sub) +
                              " fases=" + num(total) +
                              " p=" + num(pp) + " q=" + num(qq) +
                              " delay_ms=" + num(req.extra[2] * 17) +
                              " transp=" + num(transp) + " " + forma +
                              " linhas_colunas=" + num(copiados) +
                              " src=" + num(sx) + "," + num(sy) + "," +
                              num(sw) + "," + num(sh) + " dst=" + num(dx) +
                              "," + num(dy));
            } else if (isStepper) {
                // 0x16/0x17: fases bordas<->centro copiadas no tick;
                // completude reproduz a copia reta historica. Log
                // group_copy historico mantido byte-identico.
                if (req.b2 == 0)
                    log.push_back("RENDER group_copy sub=" + num(sub) +
                                  " b2=0 b3=" + num(req.b3) +
                                  " b4=" + num(req.b4) +
                                  " src=" + num(sx) + "," + num(sy) +
                                  "," + num(sw) + "," + num(sh) +
                                  " dst=" + num(dx) + "," + num(dy) +
                                  " (fundo)");
                else
                    log.push_back("RENDER group_copy sub=" + num(sub) +
                                  " b2=" + num(req.b2) +
                                  " b3=" + num(req.b3) +
                                  " b4=" + num(req.b4) +
                                  " src=" + num(sx) + "," + num(sy) +
                                  "," + num(sw) + "," + num(sh) +
                                  " dst=" + num(dx) + "," + num(dy));
            } else if (req.mode == 9) {
                screen_.fillRect(dx, dy, sw, sh, indexColor(req.b2));
                for (int yy = dy; yy < dy + sh; ++yy)
                    for (int xx = dx; xx < dx + sw; ++xx)
                        if (xx >= 0 && xx < kGameW && yy >= 0 && yy < kGameH)
                            screenIdx_[size_t(yy) * kGameW + xx] =
                                uint8_t(req.b2);
                log.push_back("RENDER group_fill sub=9 cor=" + num(req.b2) +
                              " rect=" + num(dx) + "," + num(dy) + "," +
                              num(sw) + "," + num(sh) + " (modelo)");
            } else if (req.b2 == 0) {
                // Fundo (b2=0): a cópia substitui o destino, marcador
                // transparente incluído — apaga janela/personagem
                // anterior. Origem/destino são b3/b4: compor na
                // superfície 2 (MUSIC ROOM, painel SCAGUL) não
                // apresenta nada até uma cópia para a 0.
                dstSurf->blitErase(*srcSurf, sx, sy, sw, sh, dx, dy);
                for (int row = 0; row < sh; ++row) {
                    const int yy = sy + row, ty = dy + row;
                    if (yy < 0 || yy >= kGameH || ty < 0 || ty >= kGameH) continue;
                    for (int col = 0; col < sw; ++col) {
                        const int xx = sx + col, tx = dx + col;
                        if (xx < 0 || xx >= kGameW || tx < 0 || tx >= kGameW) continue;
                        (*dstIdx)[size_t(ty) * kGameW + tx] =
                            (*srcIdx)[size_t(yy) * kGameW + xx];
                    }
                }
                log.push_back("RENDER group_copy sub=" + num(req.mode) +
                              " b2=0 b3=" + num(req.b3) + " b4=" + num(req.b4) +
                              " src=" + num(sx) + "," + num(sy) + "," +
                              num(sw) + "," + num(sh) + " dst=" + num(dx) +
                              "," + num(dy) + " (fundo)");
            } else {
                // b2 = índice transparente da cópia: pixels da origem
                // com esse índice (e os de alfa 0) não escrevem.
                for (int row = 0; row < sh; ++row) {
                    const int yy = sy + row, ty = dy + row;
                    if (yy < 0 || yy >= kGameH || ty < 0 || ty >= kGameH) continue;
                    for (int col = 0; col < sw; ++col) {
                        const int xx = sx + col, tx = dx + col;
                        if (xx < 0 || xx >= kGameW || tx < 0 || tx >= kGameW) continue;
                        if ((*srcIdx)[size_t(yy) * kGameW + xx] == req.b2) continue;
                        const Rgba c = srcSurf->px[size_t(yy) * kGameW + xx];
                        if (c.a != 0) dstSurf->px[size_t(ty) * kGameW + tx] = c;
                        else if ((*srcIdx)[size_t(yy) * kGameW + xx] == 0)
                            // Índice 0 dentro do sprite é o contorno
                            // preto: no original o marcador 0xf7 volta
                            // a 0 no blit (4033c0); o fundo do sprite é
                            // o índice b2, já pulado acima. Comparação
                            // pixel a pixel: sem isto os
                            // contornos do personagem somem (3.810 px).
                            dstSurf->px[size_t(ty) * kGameW + tx] = {0, 0, 0, 255};
                        else continue;
                        (*dstIdx)[size_t(ty) * kGameW + tx] =
                            (*srcIdx)[size_t(yy) * kGameW + xx];
                    }
                }
                log.push_back("RENDER group_copy sub=" + num(req.mode) +
                              " b2=" + num(req.b2) + " b3=" + num(req.b3) +
                              " b4=" + num(req.b4) + " src=" + num(sx) +
                              "," + num(sy) + "," + num(sw) + "," + num(sh) +
                              " dst=" + num(dx) + "," + num(dy));
            }
            if (req.mode == 0x16 || req.mode == 0x17) {
                // Geometria provada do stepper (fxPhaseRows); as
                // fases sao copiadas no tick e a completude aplica
                // a copia reta historica como estado final.
                const int pp = (req.extra[0] + 1) % 640;
                const int qq = req.extra[1] % 640;
                log.push_back("RENDER group_fx sub=" + num(req.mode) +
                              " fases=" + num(fxPhaseCount(pp, qq)) +
                              " p=" + num(pp) + " q=" + num(qq) +
                              " delay_ms=" + num(req.extra[2] * 17) +
                              (req.mode == 0x16 ? " bordas->centro"
                                                : " centro->bordas"));
            } else if (req.mode == 0x1d) {
                log.push_back("RENDER group_fx sub=29 dissolve sincrono"
                              " (0x412d30, ordem aleatoria de blocos;"
                              " estado final aplicado)");
            }
            ++stats_.groupCopies;
            break;
        }
        case RenderKind::FxTableLoad: {
            std::string err;
            auto img = loadMrs(req.name, err);
            if (!img) {
                ++stats_.spriteFailures;
                stats_.lastError = err;
                log.push_back("RENDER fx_fail name=" + req.name + " erro=" + err);
                break;
            }
            installFxTable(req.name, img);
            log.push_back("RENDER fx_load name=" + req.name +
                          " records=" + num(int(img->fx.size())));
            break;
        }
        case RenderKind::FxRenderPass: {
            // FUN_00402d00 chama FUN_00402c10(i, 0) em todos os
            // registros: desliga cada um e redesenha a fatia LUT[0]
            // dos que estavam ligados. Só desenhar sem desligar
            // deixava o tick FX pintando sobre a tela seguinte.
            ++stats_.fxPasses;
            int drawn = 0;
            if (fxImage_) {
                for (size_t i = 0; i < fxImage_->fx.size(); ++i)
                    if (setFxRecordEnabled(i, false)) ++drawn;
            }
            log.push_back("RENDER fx_pass name=" +
                          (fxName_.empty() ? std::string("-") : fxName_) +
                          " records_desenhados=" + num(drawn) +
                          " records_desligados=" +
                          num(fxImage_ ? int(fxImage_->fx.size()) : 0));
            break;
        }
        case RenderKind::Rectangle: {
            // FUN_0040b9f0: mode = byte&3, flags = byte>>2 = índice
            // de superfície (callees 0x410620/0x410660/0x4106a0
            // desenham em display+0xbd8+4*flags e só invalidam a
            // janela se flags==0; fase 2). mode0 preenche (403310,
            // caixa de diálogo cor0 provada), mode1 contorno, mode2
            // preenche+contorno e cai no mode3, que instala o
            // dissolve de 64 células 0x4130c0 sem pôr op=-1 (tick
            // 0x413110 consome uma célula por tick).
            const Rgba c = indexColor(req.color);
            Surface* surf = req.flags <= 4 ? &surfaceByIndex(req.flags)
                                           : nullptr;
            if (surf) {
                if (req.mode == 0 || req.mode == 2)
                    surf->fillRect(req.x, req.y, req.w, req.h, c);
                if (req.mode == 1 || req.mode == 2 || req.mode == 3)
                    surf->frameRect(req.x, req.y, req.w, req.h, c);
                if (req.flags <= 4) { // índice p/ cópias 0x36
                    auto& tidx = idxByIndex(req.flags);
                    for (int yy = req.y; yy < req.y + req.h; ++yy)
                        for (int xx = req.x; xx < req.x + req.w; ++xx)
                            if (xx >= 0 && xx < kGameW && yy >= 0 &&
                                yy < kGameH)
                                tidx[size_t(yy) * kGameW + xx] =
                                    uint8_t(req.color);
                }
            }
            if (req.mode == 3) {
                // mode2 também instala (fallthrough) mas pôs op=-1
                // antes: o tick nunca o consome. Só mode3 congela.
                installPending(0x3a);
                pending_.total = 64; // grade 8x8 de células
            }
            ++stats_.rectangles;
            log.push_back("RENDER rect mode=" + num(req.mode) +
                          " cor=" + num(req.color) + " flags=" + num(req.flags) +
                          " rect=" + num(req.x) + "," + num(req.y) + "," +
                          num(req.w) + "," + num(req.h) +
                          " superficie=" + num(req.flags) +
                          (surf ? "" : " (sem modelo, só registo)"));
            break;
        }
        case RenderKind::AnimStart:
            // 0x40bca0: count/dx/dy em display+0x24dc/d4/d8,
            // counter=0, state=0; sem op=-1. O tick 0x40f719 abana
            // a janela (-d, +d, -d...) e restaura+conclui quando
            // counter>=count (fase 2).
            installPending(0x3b);
            pending_.count = req.mode;
            pending_.dx = req.x;
            pending_.dy = req.y;
            log.push_back("RENDER anim_start id=" + num(req.mode) +
                          " dx=" + num(req.x) + " dy=" + num(req.y) +
                          " (shake da janela, tick 0x40f719)");
            break;
        case RenderKind::FadeCtrl: {
            // Handler 0x40bd10 (secao 60): corpo [mode][v][b2][b3][b4].
            // Modo 0 grava entrada v do banco 0 com
            // RGB=(b3,b4,b2)*17 (4133f0: bytes da entrada sao
            // R,G,B nessa ordem); 1 aplica banco 0 (1..247);
            // 2 salva banco 0; 3 restaura salvo no banco 0;
            // 5 copia banco 1 (staging) para banco 0 sem aplicar;
            // 4 fade assincrono da paleta ativa para o banco 0;
            // 6 preenche banco 0/destino com RGB=(b3,b4,b2) cru
            // (410810, sem *17: o uso real e ff ff ff) e faz fade.
            // Duracao 4/6: v*1600/3 ms; stepper interpola 1..247.
            fadeMode_ = req.mode;
            fadeValue_ = req.color;
            const int dur = (req.mode == 4 || req.mode == 6)
                                ? req.color * 1600 / 3 : 0;
            switch (req.mode) {
                case 0:
                    if (req.color > 0 && req.color < 255) {
                        auto& e = paletteBanks_[0][size_t(req.color)];
                        e = {uint8_t(req.ops[1] * 17),
                             uint8_t(req.ops[2] * 17),
                             uint8_t(req.ops[0] * 17), 255};
                    }
                    break;
                case 1:
                    applyPaletteBank0();
                    break;
                case 2:
                    paletteSaved_ = paletteBanks_[0];
                    break;
                case 3:
                    paletteBanks_[0] = paletteSaved_;
                    break;
                case 4:
                    startPaletteFade(paletteBanks_[0], dur);
                    installPending(0x3c);
                    pending_.durMs = dur;
                    break;
                case 5:
                    paletteBanks_[0] = paletteBanks_[1];
                    paletteBankValid_[0] = paletteBankValid_[1];
                    break;
                case 6: {
                    PaletteTable dest = paletteActive_;
                    for (int i = 1; i <= 254; ++i) {
                        dest[size_t(i)] = {uint8_t(req.ops[1]),
                                           uint8_t(req.ops[2]),
                                           uint8_t(req.ops[0]), 255};
                        paletteBanks_[0][size_t(i)] = dest[size_t(i)];
                    }
                    startPaletteFade(dest, dur);
                    installPending(0x3c);
                    pending_.durMs = dur;
                    break;
                }
                default:
                    break;
            }
            log.push_back("RENDER fade mode=" + num(req.mode) +
                          " v=" + num(req.color) +
                          " duracao_ms=" + num(dur) +
                          (req.mode == 4 || req.mode == 6
                               ? " (assincrono, stepper de paleta)"
                               : " (sincrono)"));
            break;
        }
        case RenderKind::ShowPageMember:
        case RenderKind::OverlayMember:
        case RenderKind::GroupPageName:
        case RenderKind::ChoiceItemNames: {
            // Skin de janela (FUN_00402310): carrega o MRS (imagem à
            // esquerda, máscara à direita; 0x0f->0xff na imagem,
            // !=0->0xff na máscara) e guarda por camada — NÃO compõe
            // na staging. O desenho é o 9-slice de FUN_00401ca0 no
            // flush/redraw da janela (drawSkin9Slice).
            std::string err;
            auto img = loadMrs(req.name, err);
            if (!img) {
                ++stats_.spriteFailures;
                stats_.lastError = err;
                log.push_back("RENDER skin_fail name=" + req.name + " erro=" + err);
                break;
            }
            if (req.kind == RenderKind::OverlayMember) skinOverlay_ = img;
            else if (req.kind != RenderKind::ChoiceItemNames) {
                skinText_ = img;
                skinDrawn_ = false;
            }
            log.push_back("RENDER skin name=" + req.name +
                          " tamanho=" + num(img->width) + "x" +
                          num(img->height) + " (guardada; 9-slice no flush)");
            break;
        }
        case RenderKind::BgFrameCtrl:
            log.push_back("RENDER bg_frame mode=" + num(req.mode) +
                          (req.mode == 1
                               ? " rect=" + num(req.x) + "," + num(req.y) + "," +
                                     num(req.w) + "," + num(req.h)
                               : " (FUN_0040d710 sem pseudo)"));
            break;
        case RenderKind::CaptureTextBg:
            captureText_ = {req.x, req.y, req.w, req.h};
            log.push_back("RENDER capture_text rect=" + num(req.x) + "," +
                          num(req.y) + "," + num(req.w) + "," + num(req.h));
            break;
        case RenderKind::CaptureOverlayBg:
            captureOverlay_ = {req.x, req.y, req.w, req.h};
            log.push_back("RENDER capture_overlay rect=" + num(req.x) + "," +
                          num(req.y) + "," + num(req.w) + "," + num(req.h));
            break;
        case RenderKind::OverlayEnable:
            overlayEnabled_ = req.mode != 0;
            log.push_back("RENDER overlay=" + num(overlayEnabled_ ? 1 : 0));
            break;
        case RenderKind::OverlaySubConfig: {
            std::string err;
            const Surface* surf = spriteSurface(req.name, err);
            if (!surf) {
                ++stats_.spriteFailures;
                stats_.lastError = err;
                log.push_back("RENDER overlay_skin_fail name=" + req.name +
                              " erro=" + err);
                break;
            }
            log.push_back("RENDER overlay_skin name=" + req.name +
                          " tamanho=" + num(surf->w) + "x" + num(surf->h) +
                          " (registada; sem compor na staging)");
            break;
        }
        case RenderKind::WindowFlush:
            drawSkin9Slice();
            log.push_back("RENDER window_flush slot=" + num(req.mode) +
                          (skinDrawn_ ? " skin=desenhada" : " skin=sem-rect"));
            break;
        case RenderKind::WindowRedraw:
            skinDrawn_ = false;
            drawSkin9Slice();
            log.push_back("RENDER window_redraw slot=" + num(req.mode) +
                          (skinDrawn_ ? " skin=desenhada" : " skin=sem-rect"));
            break;
        case RenderKind::WindowResize:
            windowRect_ = {req.x, req.y, req.w, req.h};
            skinDrawn_ = false;
            log.push_back("RENDER window_resize slot=" + num(req.mode) +
                          " rect=" + num(req.x) + "," + num(req.y) + "," +
                          num(req.w) + "," + num(req.h));
            break;
    }
    return log;
}

void RenderService::drawSkin9Slice() {
    // FUN_00401ca0 + tile FUN_00402440 (stride 96, máscara a +48):
    // tiles 16 px de largura (srcX 0/16/32), topo srcY=0 h=10,
    // meio srcY=16 h=20 passo 20, fundo srcY=30 h=10 (modo texto
    // a1=20/a2=10). dst = (dst & máscara) | imagem, com a imagem já
    // transformada por FUN_00402310 (0x0f->0xff; máscara !=0->0xff).
    // Cor: o original resolve 0xff/1 na paleta global da cena; sem
    // paleta global, usa-se a rampa medida na captura Wine do frame
    // (0xff=(170,102,85), 1=(119,68,51)) — modelo documentado.
    if (skinDrawn_ || !skinText_) return;
    const int x = windowRect_[0], y = windowRect_[1];
    const int w = windowRect_[2], h = windowRect_[3];
    if (w < 32 || h < 20) return;
    const auto& img = *skinText_;
    if (img.width < 96 || img.height < 40) return;
    auto tile = [&](int sx, int sy, int dx, int dy, int tw, int th) {
        for (int row = 0; row < th; ++row)
            for (int col = 0; col < tw; ++col) {
                const size_t si = size_t(sy + row) * img.width + sx + col;
                if (si + 48 >= img.pixels.size()) continue;
                uint8_t v = img.pixels[si];
                if (v == 0x0f) v = 0xff;
                const bool maskKeep = img.pixels[si + 48] != 0;
                if (v == 0 && maskKeep) continue;  // dst preservado
                const Rgba c = v == 0xff ? Rgba{170, 102, 85, 255}
                               : v == 1  ? Rgba{119, 68, 51, 255}
                                         : Rgba{0, 0, 0, 255};
                screen_.put(dx + col, dy + row, c);
                if (dx + col >= 0 && dx + col < kGameW &&
                    dy + row >= 0 && dy + row < kGameH)
                    screenIdx_[size_t(dy + row) * kGameW + dx + col] = v;
            }
    };
    struct Col { int sx, dx; };
    std::vector<Col> cols{{0, x}};
    for (int dx = x + 16; dx < x + w - 16; dx += 16) cols.push_back({16, dx});
    cols.push_back({32, x + w - 16});
    struct Row { int sy, dy, th; };
    std::vector<Row> rows{{0, y, 10}};
    for (int dy = y + 10; dy < y + h - 10; dy += 20) rows.push_back({16, dy, 20});
    rows.push_back({30, y + h - 10, 10});
    for (const auto& r : rows)
        for (const auto& c : cols) tile(c.sx, r.sy, c.dx, r.dy, 16, r.th);
    skinDrawn_ = true;
}


void RenderService::installFxTable(std::string name,
                                   std::shared_ptr<const MrsImage> img) {
    fxName_ = std::move(name);
    fxImage_ = std::move(img);
    fxRuntime_.clear();
    if (fxImage_)
        for (const auto& rec : fxImage_->fx)
            fxRuntime_.push_back({rec.stepIndex, rec.stepDelay,
                                  rec.enabled != 0});
}

void RenderService::installPending(int op) {
    pending_ = Pending{};
    pending_.op = op;
    pending_.startMs = virtualNowMs_;
}

void RenderService::copyFxPhase(int phase) {
    // Uma fase do stepper 0x36 (secao 64): linhas/colunas da
    // geometria provada (fxPhaseRows/fxPhaseCols), copiadas da
    // fotografia da origem respeitando o transparente do
    // instalador (+0x245c; 0xff copia sempre). Pixel de alfa 0 com
    // indice 0 e o contorno preto, como nas copias 0x36 de sempre.
    if (!pending_.fxActive || pending_.fxSub == 0x20) return;
    Surface& dst = surfaceByIndex(pending_.fxB4);
    auto& dstIdx = idxByIndex(pending_.fxB4);
    const Surface& src = pending_.fxSrcSnap;
    const auto& srcIdx = pending_.fxSrcIdxSnap;
    const int transp = pending_.fxTransp;
    auto copyPx = [&](int xx, int yy, int tx, int ty) {
        if (yy < 0 || yy >= kGameH || ty < 0 || ty >= kGameH ||
            xx < 0 || xx >= kGameW || tx < 0 || tx >= kGameW)
            return;
        const uint8_t idx = srcIdx[size_t(yy) * kGameW + xx];
        if (transp != 0xff && idx == transp) return;
        const Rgba c = src.px[size_t(yy) * kGameW + xx];
        if (c.a != 0) dst.px[size_t(ty) * kGameW + tx] = c;
        else if (idx == 0)
            dst.px[size_t(ty) * kGameW + tx] = {0, 0, 0, 255};
        else return;
        dstIdx[size_t(ty) * kGameW + tx] = idx;
    };
    const int sub = pending_.fxSub;
    for (int r : fxPhaseRows(sub, pending_.fxSh, pending_.fxP,
                             pending_.fxQ, phase, pending_.fxSy))
        for (int col = 0; col < pending_.fxSw; ++col)
            copyPx(pending_.fxSx + col, pending_.fxSy + r,
                   pending_.fxDx + col, pending_.fxDy + r);
    for (int c : fxPhaseCols(sub, pending_.fxSw, pending_.fxP,
                             pending_.fxQ, phase, pending_.fxSx))
        for (int row = 0; row < pending_.fxSh; ++row)
            copyPx(pending_.fxSx + c, pending_.fxSy + row,
                   pending_.fxDx + c, pending_.fxDy + row);
}

void RenderService::completeFxAnim() {
    // Estado final byte-identico ao de antes da secao 64: fases
    // restantes da uniao e, em 0x16/0x17, a copia reta historica
    // (b2=0 apaga com o marcador; b2!=0 respeita o transparente),
    // restaurando antes as linhas de overshoot que as fases
    // tocaram fora do retangulo (espelho com srcY>0).
    if (!pending_.fxActive) return;
    for (int ph = pending_.phase; ph < pending_.total; ++ph)
        copyFxPhase(ph);
    if (pending_.fxSub == 0x16 || pending_.fxSub == 0x17) {
        Surface& dst = surfaceByIndex(pending_.fxB4);
        auto& dstIdx = idxByIndex(pending_.fxB4);
        const int sx = pending_.fxSx, sy = pending_.fxSy;
        const int sw = pending_.fxSw, sh = pending_.fxSh;
        const int dx = pending_.fxDx, dy = pending_.fxDy;
        for (int ph = 0; ph < pending_.total; ++ph)
            for (int r : fxPhaseRows(pending_.fxSub, sh, pending_.fxP,
                                     pending_.fxQ, ph, sy)) {
                if (r >= 0 && r < sh) continue;
                const int ty = dy + r;
                if (ty < 0 || ty >= kGameH) continue;
                for (int col = 0; col < sw; ++col) {
                    const int tx = dx + col;
                    if (tx < 0 || tx >= kGameW) continue;
                    dst.px[size_t(ty) * kGameW + tx] =
                        pending_.fxDstSnap.px[size_t(ty) * kGameW + tx];
                    dstIdx[size_t(ty) * kGameW + tx] =
                        pending_.fxDstIdxSnap[size_t(ty) * kGameW + tx];
                }
            }
        const Surface& src = pending_.fxSrcSnap;
        const auto& srcIdx = pending_.fxSrcIdxSnap;
        if (pending_.fxB2 == 0) {
            dst.blitErase(src, sx, sy, sw, sh, dx, dy);
            for (int row = 0; row < sh; ++row) {
                const int yy = sy + row, ty = dy + row;
                if (yy < 0 || yy >= kGameH || ty < 0 || ty >= kGameH)
                    continue;
                for (int col = 0; col < sw; ++col) {
                    const int xx = sx + col, tx = dx + col;
                    if (xx < 0 || xx >= kGameW || tx < 0 || tx >= kGameW)
                        continue;
                    dstIdx[size_t(ty) * kGameW + tx] =
                        srcIdx[size_t(yy) * kGameW + xx];
                }
            }
        } else {
            for (int row = 0; row < sh; ++row) {
                const int yy = sy + row, ty = dy + row;
                if (yy < 0 || yy >= kGameH || ty < 0 || ty >= kGameH)
                    continue;
                for (int col = 0; col < sw; ++col) {
                    const int xx = sx + col, tx = dx + col;
                    if (xx < 0 || xx >= kGameW || tx < 0 || tx >= kGameW)
                        continue;
                    const uint8_t idx = srcIdx[size_t(yy) * kGameW + xx];
                    if (idx == pending_.fxB2) continue;
                    const Rgba c = src.px[size_t(yy) * kGameW + xx];
                    if (c.a != 0) dst.px[size_t(ty) * kGameW + tx] = c;
                    else if (idx == 0)
                        dst.px[size_t(ty) * kGameW + tx] = {0, 0, 0, 255};
                    else continue;
                    dstIdx[size_t(ty) * kGameW + tx] = idx;
                }
            }
        }
    }
    pending_.fxActive = false;
    pending_.fxSrcSnap = Surface{};
    pending_.fxDstSnap = Surface{};
    pending_.fxSrcIdxSnap.clear();
    pending_.fxDstIdxSnap.clear();
}

void RenderService::finishPendingFx() {
    if (pending_.op != 0x36 || !pending_.fxActive) return;
    completeFxAnim();
    pending_ = Pending{};
}

void RenderService::setCursorAnim(int base, int count, int periodMs) {
    // 0x407510/0x4074e0: base, frame=0, count, período p*17 ms ou
    // -1 estático; deadline = now + período.
    cursorBase_ = base;
    cursorFrame_ = 0;
    cursorCount_ = count;
    cursorPeriodMs_ = periodMs;
    cursorDeadlineMs_ = virtualNowMs_ + (periodMs > 0 ? periodMs : 0);
}

std::vector<std::string> RenderService::advanceVirtual(int64_t ms) {
    // Avança em quanta até ao próximo tick (último+18): fase
    // determinística ancorada no relógio virtual, sem parede.
    std::vector<std::string> log;
    int64_t remaining = ms;
    while (remaining > 0) {
        const int64_t nextTickAt = lastTickMs_ + 18;
        if (virtualNowMs_ + remaining < nextTickAt) {
            virtualNowMs_ += remaining;
            break;
        }
        remaining -= nextTickAt - virtualNowMs_;
        auto lines = tick(nextTickAt);
        log.insert(log.end(), lines.begin(), lines.end());
    }
    return log;
}

std::vector<std::string> RenderService::tick(int64_t nowMs) {
    std::vector<std::string> log;
    if (nowMs > virtualNowMs_) virtualNowMs_ = nowMs;
    // Gate do OnIdle 0x401a30: só ticka se now > último+17, e o
    // último passa a ser now (não +=17): período efetivo >=18 ms
    // a resolução de 1 ms, ~17 ms no timeGetTime do original.
    if (nowMs <= lastTickMs_ + 17) return log;
    lastTickMs_ = nowMs;
    ++stats_.ticks;
    const std::string t = " tick=" + num(stats_.ticks);

    // 1) Cursor animado 0x407570: período<0 estático; no deadline
    //    avança um frame (deadline += período, sem recuperar
    //    atraso) e reaplica se o mouse está na janela (host).
    if (cursorPeriodMs_ >= 0 && cursorCount_ > 0 &&
        nowMs >= cursorDeadlineMs_) {
        cursorDeadlineMs_ += cursorPeriodMs_;
        cursorFrame_ = (cursorFrame_ + 1) % cursorCount_;
        log.push_back("TICK cursor frame=" + num(cursorFrame_) +
                      " slot=" + num(cursorSlot()) + t);
    }

    // 2) Registros FX 0x402850 (display+0x3c), todo tick: gates
    //    rec[0]!=0, rec[5]==0, rec[3]==0 (senão rec[3]--); passo
    //    rec[2]++ com wrap em rec[1]; blit da fatia LUT[rec[2]]
    //    (mesma fatia do render pass 0x39); novo delay é o byte
    //    que segue o u16 da LUT em disco (runtime rec+0x18+8*step,
    //    lido pelo loader FUN_00402960), ou rand()&0x3f se zero
    //    (CRT MSVC,
    //    seed default 1 — modelo; srand do original sem prova).
    if (fxImage_) {
        for (size_t i = 0; i < fxImage_->fx.size() &&
                           i < fxRuntime_.size(); ++i) {
            const auto& rec = fxImage_->fx[i];
            auto& rt = fxRuntime_[i];
            if (!rt.enabled || rec.intersect) continue;
            if (rt.delay > 0) { --rt.delay; continue; }
            ++rt.step;
            if (rt.step >= rec.stepLimit) rt.step = 0;
            if (rt.step < 16) drawFxSlice(rec, rt.step);
            int dly = rt.step < 16 ? rec.lutByte[rt.step] : 0;
            if (dly == 0) {
                fxRandState_ = fxRandState_ * 214013u + 2531011u;
                dly = int((fxRandState_ >> 16) & 0x7fff) & 0x3f;
            }
            rt.delay = dly;
            ++stats_.fxPasses;
            log.push_back("TICK fx_record idx=" + num(int(i)) +
                          " step=" + num(rt.step) +
                          " delay=" + num(dly) + t);
        }
    }

    // 3) Contador display+0x202c-- (0x40f4b6), antes do switch.
    if (counter202c_ > 0) --counter202c_;

    // 4) Switch pelo opcode pendente (0x40f4a0): reset assíncrono
    //    op=-1 ao concluir. Sem pendente, nada (default 0x40fe77).
    if (pending_.op < 0) return log;
    auto conclude = [&](const std::string& extra) {
        log.push_back("TICK conclui op=0x" +
                      [&] { char b[8]; std::snprintf(b, sizeof(b), "%02x",
                                                     pending_.op);
                            return std::string(b); }() +
                      extra + t + " (op=-1, reset assincrono)");
        pending_ = Pending{};
        ++stats_.tickConcludes;
    };
    switch (pending_.op) {
        case 0x24: case 0x32: case 0x35: case 0x3c: {
            // Fade stepper 0x40f4f4: interpola 1..247 em
            // currentPalette() durante a espera e aplica o
            // destino ao concluir (elapsed>=dur).
            const int64_t elapsed = nowMs - pending_.startMs;
            if (elapsed >= pending_.durMs) {
                if (pending_.op == 0x35) bgVisible_ = true; // +0x1824=1
                finishPaletteFade();
                conclude(" dur_ms=" + num(pending_.durMs));
            }
            break;
        }
        case 0x36: {
            // Stepper 0x410d40: uma fase por tick (+ delay s3
            // ticks entre fases), copiando os pixels da fase
            // (secao 64); 0x20 total=-1 nunca copia nem conclui.
            if (pending_.total < 0) break;
            if (pending_.wait > 0) { --pending_.wait; break; }
            if (pending_.phase < pending_.total)
                copyFxPhase(pending_.phase);
            ++pending_.phase;
            pending_.wait = pending_.delayTicks;
            if (pending_.phase >= pending_.total) {
                completeFxAnim();
                conclude(" fases=" + num(pending_.total));
            } else
                log.push_back("TICK fx36 fase=" + num(pending_.phase) +
                              "/" + num(pending_.total) + t);
            break;
        }
        case 0x3a: {
            // Dissolve 0x413110: uma célula 8x8 por tick, ordem
            // aleatória no original (rand); modelo determinístico
            // só conta as 64 células (pixels já no estado final).
            ++pending_.phase;
            if (pending_.phase >= pending_.total)
                conclude(" celulas=64");
            break;
        }
        case 0x3b: {
            // Shake 0x40f719: counter>=count restaura e conclui;
            // senão state 0:-d->1, 1:+d->2, 2:-d,counter++->1, e
            // display+0x202c=2 a cada tick de animação.
            if (pending_.counter >= pending_.count) {
                pending_.offX = pending_.offY = 0;
                conclude(" shake count=" + num(pending_.count) +
                         " offset=0,0");
                break;
            }
            if (pending_.state == 0) {
                pending_.offX = -pending_.dx;
                pending_.offY = -pending_.dy;
                pending_.state = 1;
            } else if (pending_.state == 1) {
                pending_.offX = pending_.dx;
                pending_.offY = pending_.dy;
                pending_.state = 2;
            } else {
                pending_.offX = -pending_.dx;
                pending_.offY = -pending_.dy;
                ++pending_.counter;
                pending_.state = 1;
            }
            counter202c_ = 2;
            log.push_back("TICK shake offset=" + num(pending_.offX) +
                          "," + num(pending_.offY) +
                          " counter=" + num(pending_.counter) + t);
            break;
        }
        case 0x83: case 0x8a: {
            // Espera 0x40f869: conclui quando +0x202c chega a 0.
            if (counter202c_ == 0) conclude(" espera202c=0");
            break;
        }
        default:
            break;
    }
    return log;
}

std::vector<std::string> RenderService::observeStep(const VmStep& step,
                                                    const ScriptVM& vm) {
    std::vector<std::string> log;
    // Passo seguinte ja e depois do stepper (VM congelada no
    // original): finalizar mantem o scripted deterministico.
    finishPendingFx();
    if (step.opcode != 0x32 && step.opcode != 0x35 &&
        step.opcode != 0x3c)
        finishPaletteFade();
    if (step.opcode == 0xa9)
        setCursorAnim(vm.cursorBase(), vm.cursorCount(),
                      vm.cursorPeriodMs());
    if (step.opcode == 0x83 || step.opcode == 0x89)
        counter202c_ = vm.displayField202C();
    if (step.opcode == 0x83 || step.opcode == 0x8a)
        installPending(step.opcode); // espera +0x202c==0 no tick
    if (step.render) {
        auto lines = apply(*step.render, &vm);
        log.insert(log.end(), lines.begin(), lines.end());
    }
    if (step.opcode == 0x70 || step.opcode == 0x76 ||
        step.opcode == 0x71) {
        // Camada de texto completo pt-br (secao 66): so exibicao,
        // chaveada por membro+pc e conferida contra o encurtado.
        std::vector<uint8_t> body = vm.winctxBody();
        if (portuguese_) {
            std::vector<uint8_t> full;
            if (substitutePtbrFull(step.member, step.pc, body, full)) {
                body = full;
                ++stats_.ptbrFullTexts;
                log.push_back("RENDER ptbr_full member=" + step.member +
                              " pc=" + std::to_string(step.pc));
            }
        }
        if (step.opcode == 0x71) {
            auto lines = drawWinctx(body, vm.winctxCursorX(),
                                    vm.winctxCursorY(), false, &vm);
            log.insert(log.end(), lines.begin(), lines.end());
        } else if (vm.winctxActive() && vm.winctxPhoneMode()) {
            // Caixa de diálogo provada nos fluxos: rect 16,328,496,64
            // antes do 0x70; cursor modelado no recuo interno.
            auto lines = drawWinctx(body, 24, 336, true, &vm);
            log.insert(log.end(), lines.begin(), lines.end());
        }
    }
    return log;
}

// Sobreposicao de graficos pt-br (secoes 56-57): rotulos que vivem
// dentro dos sprites MRS e nao mudam com o idioma do script.
// Desenho do port sobre uma copia do frame apresentado; asset e
// screen interna intactos. Cada grupo so desenha com sonda de
// pixel do painel casando na tela corrente, e paineis do atlas
// WINDOW tambem exigem o recorte rastreado na copia 0x36 sub=2.
// Fora de pt-br a copia e byte-identica.
//
// Qualidade (secao 57, bug da 0.1.27): a
// versao anterior cobria retangulo menor que o rotulo original
// (passo de linha 18 contra 16 do titulo, largura curta no
// status) e reduzia o glifo de dialogo com OR de colunas/linhas,
// deformando letra, acento e cedilha e deixando resto do ingles
// entre linhas. Agora: retangulo cobre a extensao inteira do
// rotulo original medida nas capturas em ingles, a tinta original
// e apagada por inpaint (pixel mais perto da cor da tinta que do
// fundo vira o fundo vizinho da mesma linha, preservando padrao
// do painel como o brilho dos botoes da agenda) e o texto PT e
// desenhado 1:1 com fonte pequena propria com alfa
// (small_font_data.hpp), sem nenhuma reducao de glifo.
Surface RenderService::presentedFrame() const {
    Surface out = screen_;
    overlayLabels_ = 0;
    // Retangulos da sobreposicao PT sao camada do port: nao
    // resolvem na paleta do script, senao a tinta inglesa apagada
    // pelo inpaint volta (indice 15 branco) e o texto PT some
    // (indice do painel). Fora da sobreposicao, paleta vale.
    std::vector<uint8_t> overlayMask(out.px.size(), 0);
    auto applyPaletteTo = [&](Surface& surf,
                              const std::vector<uint8_t>& mask) {
        // Frame indexado do original: indice 1..247 resolve na
        // paleta ativa/interpolada. A screen RGBA interna nao e
        // tocada, para copias do script nao herdarem o tom.
        const PaletteTable pal = currentPalette();
        for (size_t i = 0; i < surf.px.size() && i < screenIdx_.size();
             ++i) {
            const int idx = screenIdx_[i];
            if (idx < 1 || idx > 247 || surf.px[i].a == 0 || mask[i])
                continue;
            const auto& c = pal[size_t(idx)];
            surf.px[i] = {c[0], c[1], c[2], 255};
        }
    };
    auto applyPalette = [&]() { applyPaletteTo(out, overlayMask); };
    if (!portuguese_) {
        applyPalette();
        return out;
    }
    auto near = [&](int x, int y, Rgba c) {
        const Rgba p = screen_.at(x, y);
        auto d = [](int a, int b) { return a > b ? a - b : b - a; };
        return d(p.r, c.r) <= 24 && d(p.g, c.g) <= 24 && d(p.b, c.b) <= 24;
    };
    auto countColor = [&](int x0, int y0, int x1, int y1, Rgba c) {
        int n = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
                if (near(x, y, c)) ++n;
        return n;
    };
    auto dist2 = [](Rgba a, Rgba b) {
        const int dr = int(a.r) - b.r, dg = int(a.g) - b.g,
                  db = int(a.b) - b.b;
        return dr * dr + dg * dg + db * db;
    };
    // Apaga a tinta original do retangulo e desenha o texto PT
    // centrado, com mistura alfa, na cor do rotulo original.
    auto label = [&](int x, int y, int w, int h, Rgba bg, Rgba ink,
                     const std::string& text, Rgba color, bool big,
                     bool alignLeft = false, bool tiny = false,
                     int leftPad = 1) {
        for (int ry = y; ry < y + h; ++ry)
            for (int rx = x; rx < x + w; ++rx)
                if (rx >= 0 && rx < kGameW && ry >= 0 && ry < kGameH)
                    overlayMask[size_t(ry) * kGameW + rx] = 1;
        for (int ry = y; ry < y + h; ++ry) {
            int rx = x;
            while (rx < x + w) {
                const Rgba p = out.at(rx, ry);
                if (dist2(p, ink) >= dist2(p, bg)) {
                    ++rx;
                    continue;
                }
                const int run = rx;
                while (rx < x + w &&
                       dist2(out.at(rx, ry), ink) < dist2(out.at(rx, ry), bg))
                    ++rx;
                const Rgba fill = run > x ? out.at(run - 1, ry)
                                          : (rx < x + w ? out.at(rx, ry) : bg);
                for (int fx = run; fx < rx; ++fx) out.put(fx, ry, fill);
            }
        }
        const auto& advance = tiny ? kSmall10Advance
                              : big ? kSmall15Advance : kSmall13Advance;
        const auto& alpha = tiny ? kSmall10Alpha
                            : big ? kSmall15Alpha : kSmall13Alpha;
        auto indexOf = [](unsigned char c) {
            return c >= 160 ? 95 + (c - 160) : c - 32;
        };
        int tw = 0;
        for (unsigned char c : text) tw += advance[indexOf(c)];
        const int tracking = tiny && tw <= 34 && text.size() > 1 ? 1 : 0;
        tw += tracking * int(text.size() - 1);
        int cx = alignLeft ? x + leftPad : x + (w - tw) / 2;
        const int cy = y + (h - kSmallGlyphH) / 2 + (big ? 0 : 2);
        for (unsigned char c : text) {
            const int idx = indexOf(c);
            if (c != ' ') {
                for (int gy = 0; gy < kSmallGlyphH; ++gy)
                    for (int gx = 0; gx < kSmallGlyphW; ++gx) {
                        const int n = gy * kSmallGlyphW + gx;
                        const uint8_t packed = alpha[idx][n / 2];
                        const int a = n % 2 ? packed & 0x0f : packed >> 4;
                        if (!a) continue;
                        const Rgba dst = out.at(cx + gx, cy + gy);
                        auto mix = [&](int fg, int bgc) {
                            return uint8_t((fg * a + bgc * (15 - a)) / 15);
                        };
                        out.put(cx + gx, cy + gy,
                                Rgba{mix(color.r, dst.r), mix(color.g, dst.g),
                                     mix(color.b, dst.b), 255});
                    }
            }
            cx += advance[idx] + tracking;
        }
        ++overlayLabels_;
    };
    const Rgba kPeach{255, 204, 187, 255};
    const Rgba kSalmon{238, 153, 136, 255};
    const Rgba kBrown{170, 102, 85, 255};
    const Rgba kDarkBrown{102, 51, 34, 255};
    const Rgba kBlack{0, 0, 0, 255};
    const Rgba kWhite{255, 255, 255, 255};

    // Painel de status + caixa de data (moldura MAIN/WINDOW).
    // Caixa preta do rotulo x527-569 (moldura x521-526,
    // separador x570, numero a partir de x606), linhas y6-24,
    // passo 48. Secao 59: na 0.1.29 o texto PT comecava em
    // x528, encostado na moldura, enquanto o ingles comeca em
    // x537 (folga de 10 px); o espaco livre a direita foi
    // marcado e o texto empurrado para dentro. Agora o
    // texto comeca em x536 (folga de 9 px, como o ingles) e o
    // separador e redesenhado em x584, usando o preto vazio
    // entre o separador original e o numero: APAR\xcaNCIA
    // (42 px) termina em x578, sem tocar moldura, separador
    // novo ou numero. Fonte de 10 px da secao 58 mantida.
    const bool status = near(516, 4, kPeach) && near(575, 16, kBlack) &&
                        near(575, 56, kBlack) && near(575, 216, kBlack);
    if (status) {
        const char* stats[6] = {"PAIX\xc3O", "APAR\xcaNCIA", "CANSA\xc7O",
                                "ESTUDOS", "FOR\xc7" "A", "ARTE"};
        for (int i = 0; i < 6; ++i) {
            const int y = 4 + i * 48;
            // Apaga o separador original guardando o padrao de
            // linhas para redesenha-lo em x584 apos o rotulo.
            bool sep[22];
            for (int ry = 0; ry < 22; ++ry) {
                sep[ry] = near(570, y + ry, kBrown);
                overlayMask[size_t(y + ry) * kGameW + 570] = 1;
                overlayMask[size_t(y + ry) * kGameW + 584] = 1;
                if (sep[ry]) out.put(570, y + ry, kBlack);
            }
            label(527, y, 58, 22, kBlack, kWhite, stats[i], kWhite,
                  false, true, true, 9);
            for (int ry = 0; ry < 22; ++ry)
                if (sep[ry]) out.put(584, y + ry, kBrown);
        }
        // Data: so com texto de data presente (caixa vazia no nome
        // e na lista CG tem bem menos marrom que a caixa cheia).
        if (countColor(520, 322, 632, 392, kBrown) > 900) {
            for (int ry = 322; ry < 392; ++ry)
                for (int rx = 520; rx < 632; ++rx)
                    overlayMask[size_t(ry) * kGameW + rx] = 1;
            // Atlas MOJI (secao 58): JUL src 168,80; AUG 200,80;
            // SEP 168,96. So o srcX nao distingue JUL de SEP e
            // AUG ficava sem traducao.
            const char* month =
                dateMonthSrcX_ == 168 && dateMonthSrcY_ == 80  ? "JUL"
                : dateMonthSrcX_ == 200 && dateMonthSrcY_ == 80 ? "AGO"
                : dateMonthSrcX_ == 168 && dateMonthSrcY_ == 96 ? "SET"
                                                                : nullptr;
            if (month)
                label(540, 326, 32, 20, kPeach, kBrown, month, kBrown,
                      false);
            // Atlas MOJI: SUN..WED src y144, THU..SAT e HOLIDAY
            // y160, colunas x128/152/176/200. So o srcX trocava
            // QUI/SEX/SAB por DOM/SEG/TER.
            const char* weekday = nullptr;
            if (dateWeekdaySrcY_ == 144)
                weekday = dateWeekdaySrcX_ == 128   ? "DOM"
                          : dateWeekdaySrcX_ == 152 ? "SEG"
                          : dateWeekdaySrcX_ == 176 ? "TER"
                          : dateWeekdaySrcX_ == 200 ? "QUA"
                                                    : nullptr;
            else if (dateWeekdaySrcY_ == 160)
                weekday = dateWeekdaySrcX_ == 128   ? "QUI"
                          : dateWeekdaySrcX_ == 152 ? "SEX"
                          : dateWeekdaySrcX_ == 176 ? "S\xc1" "B"
                          : dateWeekdaySrcX_ == 200 ? "FER"
                                                    : nullptr;
            if (weekday)
                label(596, 326, 36, 20, kPeach, kBrown, weekday, kBrown,
                      false);
            // Atlas MOJI completo (secao 58): MORNING 0,112;
            // DAY TIME 56,112; EVENING 112,112; NIGHT 168,112;
            // EARLY MORNING 0,152; MIDNIGHT 56,152. O mapa
            // anterior deslocava MORNING/DAY TIME/EVENING e
            // nao cobria NIGHT nem MIDNIGHT.
            const char* period[2] = {nullptr, nullptr};
            if (datePeriodSrcY_ == 152 && datePeriodSrcX_ == 0) {
                period[0] = "MANH\xc3";
                period[1] = "CEDO";
            } else if (datePeriodSrcY_ == 152 && datePeriodSrcX_ == 56) {
                period[0] = "MEIA";
                period[1] = "NOITE";
            } else if (datePeriodSrcY_ == 112 && datePeriodSrcX_ == 0) {
                period[0] = "MANH\xc3";
            } else if (datePeriodSrcY_ == 112 && datePeriodSrcX_ == 56) {
                period[0] = "DIA";
            } else if (datePeriodSrcY_ == 112 && datePeriodSrcX_ == 112) {
                period[0] = "TARDE";
            } else if (datePeriodSrcY_ == 112 && datePeriodSrcX_ == 168) {
                period[0] = "NOITE";
            }
            if (period[0] && period[1]) {
                label(532, 350, 52, 20, kPeach, kBrown, period[0],
                      kBrown, false);
                label(532, 370, 52, 20, kPeach, kBrown, period[1],
                      kBrown, false);
            } else if (period[0]) {
                label(532, 360, 52, 20, kPeach, kBrown, period[0],
                      kBrown, false);
            }
        }
    }

    // Painel da agenda (sprite SCAGUL).
    if (near(100, 68, Rgba{238, 51, 102, 255}) &&
        near(16, 28, Rgba{238, 153, 136, 255})) {
        label(20, 18, 164, 24, kSalmon, kDarkBrown, "AGENDA DE HOJE",
              kDarkBrown, true);
        label(16, 56, 168, 24, Rgba{238, 51, 102, 255}, kWhite,
              "A\xc7\xc3O", kWhite, true);
        label(16, 86, 52, 18, Rgba{102, 153, 119, 255}, kWhite, "DIA",
              kWhite, false);
        label(16, 110, 52, 18, Rgba{119, 102, 238, 255}, kWhite,
              "TARDE", kWhite, false);
        label(16, 134, 52, 18, Rgba{68, 85, 119, 255}, kWhite,
              "NOITE", kWhite, false);
        label(56, 178, 136, 24, kPeach, kBlack, "CALEND\xc1RIO",
              kDarkBrown, true);
        label(56, 210, 136, 24, kPeach, kBlack, "EXECUTAR",
              kDarkBrown, true);
        label(56, 258, 136, 24, kPeach, kBlack, "TELA ANTERIOR",
              kDarkBrown, true);
    }

    // Paineis do atlas WINDOW: recorte rastreado + fundo marrom.
    // Linhas do original com passo 16 e tinta de 12 px de altura.
    auto panel = [&](int sx, int sy, int px, int py) {
        return panelSrcX_ == sx && panelSrcY_ == sy &&
               near(px, py, kBrown);
    };
    if (panel(0, 0, 260, 170)) {  // menu do titulo, dst 248,156
        const char* items[5] = {"COME\xc7" "AR DO IN\xcd" "CIO", "CONTINUAR",
                                "GALERIA CG", "SALA DE M\xdaSICA",
                                "SAIR DO JOGO"};
        for (int i = 0; i < 5; ++i)
            label(254, 164 + i * 16, 132, 16, kBrown, kWhite, items[i],
                  kWhite, true);
    } else if (panel(120, 120, 210, 110)) {  // menu, dst 200,96
        const char* items[4] = {"A\xc7\xc3O DE HOJE", "ITENS",
                                "SISTEMA", "VOLTAR AO T\xcdTULO"};
        for (int i = 0; i < 4; ++i)
            label(206, 102 + i * 16, 140, 16, kBrown, kWhite, items[i],
                  kWhite, true);
    } else if (panel(120, 208, 226, 122)) {  // sistema, dst 216,112
        // Faixa do painel de menu atras do sistema.
        if (near(210, 104, kBrown))
            label(206, 102, 140, 14, kBrown, kWhite, "A\xc7\xc3O DE HOJE",
                  kWhite, false);
        const char* items[4] = {"CARREGAR", "SALVAR", "SOM", "TELA SD"};
        for (int i = 0; i < 4; ++i)
            label(222, 118 + i * 16, 140, 16, kBrown, kWhite, items[i],
                  kWhite, true);
    } else if (panel(424, 0, 200, 110)) {  // confirmar load
        label(188, 102, 176, 16, kBrown, kWhite, "CARREGAR DADOS",
              kWhite, true);
        label(188, 118, 176, 16, kBrown, kWhite, "N\xc3O CARREGAR",
              kWhite, true);
    } else if (panel(424, 56, 200, 110)) {  // confirmar save
        label(188, 102, 176, 16, kBrown, kWhite, "SALVAR DADOS",
              kWhite, true);
        label(188, 118, 176, 16, kBrown, kWhite, "N\xc3O SALVAR",
              kWhite, true);
    } else if (panel(344, 232, 380, 176)) {  // som OFF/ON, dst 360,160
        label(364, 166, 64, 16, kBrown, kWhite, "DESLIGADO", kWhite,
              false);
        label(364, 182, 64, 16, kBrown, kWhite, "LIGADO", kWhite,
              false);
    } else if (panel(272, 120, 380, 192)) {  // tela YES/NO
        label(364, 182, 80, 16, kBrown, kWhite, "SIM", kWhite, true);
        label(364, 198, 80, 16, kBrown, kWhite, "N\xc3O", kWhite,
              true);
    } else if (panel(360, 176, 290, 190)) {  // sair, dst 272,176
        label(276, 182, 96, 16, kBrown, kWhite, "CONTINUAR", kWhite,
              false);
        label(276, 198, 96, 16, kBrown, kWhite, "SAIR", kWhite, false);
    }

    // Tela do nome (sprite NAME3): estrelas laterais ficam.
    if (near(60, 40, kPeach) && near(352, 248, kPeach) &&
        near(256, 340, kBlack)) {
        label(162, 38, 204, 20, kPeach, kBlack, "ESCOLHA SEU NOME",
              kBlack, true);
        label(324, 238, 56, 18, kPeach, kBlack, "VOLTAR", kBlack,
              true);
        label(392, 238, 52, 18, kPeach, kBlack, "PRONTO", kBlack,
              true);
    }

    // CLICK MOUSE da tela de titulo (recorte dst 208,304).
    if (near(220, 312, kWhite) && near(420, 312, kWhite) &&
        countColor(208, 304, 432, 320, kBlack) > 40)
        label(204, 302, 232, 20, kWhite, kBlack, "CLIQUE COM O MOUSE",
              kBlack, true);

    // Lista CG: MANUAL/AUTO ja sao portugues; ETC. CG e texto do
    // script em ingles, coberto aqui.
    if (near(444, 208, kBrown) && near(100, 270, Rgba{68, 85, 119, 255}))
        label(60, 258, 88, 22, Rgba{68, 85, 119, 255}, kWhite,
              "OUTROS CG", kWhite, false);

    // MUSIC ROOM (sprite CDPLAY1): marcacoes do aparelho.
    if (near(136, 224, Rgba{85, 85, 119, 255}) &&
        near(320, 224, Rgba{51, 51, 85, 255})) {
        label(120, 72, 48, 22, kBlack, kWhite, "LIGA", kWhite, false);
        label(120, 208, 48, 22, kBlack, kWhite, "LIGA", kWhite, false);
        label(386, 242, 40, 24, Rgba{17, 17, 51, 255}, kWhite, "ABRE",
              kWhite, false);
    }

    // Calendario da agenda (sprite CARENDA, secao 65): painel
    // plano de 192x288 copiado para dst 200,8 nos tres meses
    // (src 0/192/384,0; provado em captura JUL/AGO/SET). Mes
    // corrente em branco no centro, vizinhos em botoes salmao:
    // JUL so botao direito, AGO os dois, SET so o esquerdo.
    // Sondas: moldura pessego, linha marrom y44, SUN vermelho e
    // salmao dos botoes; agenda sem calendario, sala, titulo,
    // menu, musica e CG nao casam (medido nas capturas).
    const int calLeft = countColor(216, 24, 264, 40, kSalmon);
    const int calRight = countColor(328, 24, 376, 40, kSalmon);
    if (near(204, 12, kPeach) && near(388, 12, kPeach) &&
        countColor(208, 44, 384, 45, kBrown) > 150 &&
        countColor(208, 48, 240, 68, Rgba{238, 51, 102, 255}) > 40 &&
        (calLeft > 200 || calRight > 200)) {
        const int month = calLeft > 200 && calRight > 200 ? 1
                          : calRight > 200                 ? 0
                                                           : 2;
        // Cabecalho: JUL. ja e portugues; AUG.->AGO., SEP.->SET.
        if (month == 0) {
            label(328, 24, 48, 16, kSalmon, kDarkBrown, "AGO.",
                  kDarkBrown, false);
        } else if (month == 1) {
            label(265, 24, 62, 16, kBlack, kWhite, "AGO.", kWhite,
                  false);
            label(328, 24, 48, 16, kSalmon, kDarkBrown, "SET.",
                  kDarkBrown, false);
        } else {
            label(216, 24, 48, 16, kSalmon, kDarkBrown, "AGO.",
                  kDarkBrown, false);
            label(265, 24, 62, 16, kBlack, kWhite, "SET.", kWhite,
                  false);
        }
        // Dias da semana, celulas de 25 px; domingo em vermelho
        // como o original, resto pessego.
        const char* days[7] = {"DOM.", "SEG.", "TER.", "QUA.",
                               "QUI.", "SEX.", "S\xc1" "B."};
        for (int i = 0; i < 7; ++i) {
            const Rgba ink = i == 0 ? Rgba{238, 51, 102, 255} : kPeach;
            label(208 + i * 25, 48, i == 6 ? 26 : 25, 20, kBlack, ink,
                  days[i], ink, false, false, true);
        }
        // Eventos do mes (numero a esquerda fica intacto).
        const Rgba kPink{255, 153, 221, 255};
        auto event = [&](int row, const char* text) {
            label(244, 216 + row * 24, 140, 16, kBlack, kPink, text,
                  kPink, false, true, true, 2);
        };
        if (month == 0) {
            event(0, "PROVA DE FIM DE PER\xcdODO");
            event(1, "CERIM\xd4NIA DE ENCERRAMENTO");
            event(2, "COMPETI\xc7\xc3O DE NATA\xc7\xc3O");
        } else if (month == 1) {
            event(2, "PROVA DE APTID\xc3O");
        } else {
            event(0, "CERIM\xd4NIA DE ABERTURA");
            event(1, "FESTIVAL DA ESCOLA");
            event(2, "PROVA DO MEIO DO PER\xcdODO");
        }
    }
    // Placas de fundo em perspectiva (frente placas):
    // lettering dentro do sprite, em plano inclinado/diagonal.
    // Texto PT renderizado com a fonte pequena e deformado por
    // homografia (quadrilatero da placa medido no sprite, que e
    // copiado em xy=0,0: coordenada do sprite = coordenada da
    // tela). Deteccao: sprite de cena rastreado no carregamento
    // (sceneSprite_, 640x400) + sondas de pixel da placa na tela
    // corrente; personagem sobre a placa derruba a sonda ou e
    // protegido pela mascara de cores da placa (so pinta/apaga
    // pixel cuja cor original e fundo/tinta da placa, distancia
    // apertada: pele/cabelo/roupa nao casam). Logo/nome/numero
    // nao sao tocados. Fora de pt-br nada disto roda.
    {
        using Quad = std::array<std::array<double, 2>, 4>;
        // Homografia quadrilatero -> quadrado unitario (solve 8x8).
        auto quadToUnit = [](const Quad& q, double m[9]) {
            double a[8][9] = {};
            const double u[4] = {0, 1, 1, 0};
            const double v[4] = {0, 0, 1, 1};
            for (int i = 0; i < 4; ++i) {
                const double x = q[i][0], y = q[i][1];
                double* r0 = a[2 * i];
                double* r1 = a[2 * i + 1];
                r0[0] = x; r0[1] = y; r0[2] = 1;
                r0[6] = -u[i] * x; r0[7] = -u[i] * y; r0[8] = u[i];
                r1[3] = x; r1[4] = y; r1[5] = 1;
                r1[6] = -v[i] * x; r1[7] = -v[i] * y; r1[8] = v[i];
            }
            for (int c = 0; c < 8; ++c) {
                int piv = c;
                for (int r = c + 1; r < 8; ++r)
                    if (std::abs(a[r][c]) > std::abs(a[piv][c])) piv = r;
                if (std::abs(a[piv][c]) < 1e-12) return false;
                if (piv != c)
                    for (int k = 0; k < 9; ++k)
                        std::swap(a[piv][k], a[c][k]);
                for (int r = 0; r < 8; ++r) {
                    if (r == c) continue;
                    const double f = a[r][c] / a[c][c];
                    for (int k = c; k < 9; ++k) a[r][k] -= f * a[c][k];
                }
            }
            for (int i = 0; i < 8; ++i) m[i] = a[i][8] / a[i][i];
            m[8] = 1;
            return true;
        };
        auto insideQuad = [&](const double m[9], int x, int y,
                              double& u, double& v) {
            const double d = m[6] * x + m[7] * y + 1;
            if (std::abs(d) < 1e-12) return false;
            u = (m[0] * x + m[1] * y + m[2]) / d;
            v = (m[3] * x + m[4] * y + m[5]) / d;
            return u >= 0 && u <= 1 && v >= 0 && v <= 1;
        };
        // Apaga a tinta original dentro de eraseQuad e desenha o
        // texto PT deformado para quad (TL,TR,BR,BL). variant:
        // 0=fonte 10px, 1=13px, 2=15px. mask: cores da placa;
        // pixel fora da mascara (personagem) nunca e tocado.
        // Cor apresentada (paleta ativa) de um pixel da tela:
        // placa em cena noturna nao pode brilhar com a cor do
        // sprite; tinta/fundo pintados amostram a cor que a
        // paleta da a placa original nesta cena.
        // Amostra do frame apresentado (paleta aplicada), nao
        // do indice isolado: copia com transparente fura o
        // indice de alguns pixels e a amostra saia errada.
        Surface presented0 = out;
        applyPaletteTo(presented0,
                       std::vector<uint8_t>(out.px.size(), 0));
        auto presentedAt = [&](int x, int y) {
            return presented0.at(x, y);
        };
        auto signText = [&](const Quad& quad, const Quad& eraseQuad,
                            Rgba bg, Rgba ink, const std::string& text,
                            int variant,
                            const std::vector<Rgba>& mask,
                            Rgba paintBg, Rgba paintInk) {
            double mErase[9], mText[9];
            if (!quadToUnit(eraseQuad, mErase) ||
                !quadToUnit(quad, mText))
                return;
            auto maskOk = [&](int x, int y) {
                if (mask.empty()) return true;
                const Rgba p = screen_.at(x, y);
                for (const Rgba& c : mask)
                    if (dist2(p, c) <= 1200) return true;
                return false;
            };
            int x0 = kGameW, x1 = 0, y0 = kGameH, y1 = 0;
            for (const auto& q : {quad, eraseQuad})
                for (const auto& p : q) {
                    x0 = std::min(x0, int(p[0]) - 2);
                    x1 = std::max(x1, int(p[0]) + 3);
                    y0 = std::min(y0, int(p[1]) - 2);
                    y1 = std::max(y1, int(p[1]) + 3);
                }
            x0 = std::max(x0, 0); y0 = std::max(y0, 0);
            x1 = std::min(x1, kGameW); y1 = std::min(y1, kGameH);
            // Bitmap alfa do texto (fonte pequena, sem reducao de
            // glifo antes da deformacao; amostragem bilinear).
            const auto& advance = variant == 0   ? kSmall10Advance
                                  : variant == 2 ? kSmall15Advance
                                                 : kSmall13Advance;
            const auto& alpha = variant == 0   ? kSmall10Alpha
                                : variant == 2 ? kSmall15Alpha
                                               : kSmall13Alpha;
            auto indexOf = [](unsigned char c) {
                return c >= 160 ? 95 + (c - 160) : c - 32;
            };
            int tw = 0;
            for (unsigned char c : text) tw += advance[indexOf(c)];
            std::vector<double> bmp(size_t(tw) * kSmallGlyphH, 0);
            int cx = 0;
            for (unsigned char c : text) {
                const int idx = indexOf(c);
                if (c != ' ')
                    for (int gy = 0; gy < kSmallGlyphH; ++gy)
                        for (int gx = 0; gx < kSmallGlyphW; ++gx) {
                            const int n = gy * kSmallGlyphW + gx;
                            const uint8_t packed = alpha[idx][n / 2];
                            const int a =
                                n % 2 ? packed & 0x0f : packed >> 4;
                            if (!a || cx + gx >= tw) continue;
                            double& dst =
                                bmp[size_t(gy) * tw + cx + gx];
                            dst = std::max(dst, a / 15.0);
                        }
                cx += advance[idx];
            }
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) {
                    double u, v;
                    const bool inErase =
                        insideQuad(mErase, x, y, u, v);
                    const bool inText = insideQuad(mText, x, y, u, v);
                    if (!inErase && !inText) continue;
                    if (!maskOk(x, y)) continue;
                    if (inErase) {
                        const Rgba p = screen_.at(x, y);
                        if (dist2(p, ink) < dist2(p, bg)) {
                            out.put(x, y, paintBg);
                            overlayMask[size_t(y) * kGameW + x] = 1;
                        }
                    }
                    if (!inText) continue;
                    // Bilinear no bitmap do texto.
                    const double bx = u * (tw - 1);
                    const double by = v * (kSmallGlyphH - 1);
                    const int ix = int(bx), iy = int(by);
                    const double fx = bx - ix, fy = by - iy;
                    auto sample = [&](int sx, int sy) {
                        sx = std::min(std::max(sx, 0), tw - 1);
                        sy = std::min(std::max(sy, 0),
                                      kSmallGlyphH - 1);
                        return bmp[size_t(sy) * tw + sx];
                    };
                    const double a =
                        sample(ix, iy) * (1 - fx) * (1 - fy) +
                        sample(ix + 1, iy) * fx * (1 - fy) +
                        sample(ix, iy + 1) * (1 - fx) * fy +
                        sample(ix + 1, iy + 1) * fx * fy;
                    if (a < 0.04) continue;
                    const Rgba dst = out.at(x, y);
                    auto mix = [&](int fg, int bgc) {
                        return uint8_t(fg * a + bgc * (1 - a) + 0.5);
                    };
                    out.put(x, y,
                            Rgba{mix(paintInk.r, dst.r),
                                 mix(paintInk.g, dst.g),
                                 mix(paintInk.b, dst.b), 255});
                    overlayMask[size_t(y) * kGameW + x] = 1;
                }
            ++overlayLabels_;
        };
        const Rgba kCream{238, 221, 153, 255};
        const Rgba kTan{187, 153, 102, 255};
        const Rgba kSignBrown{136, 102, 68, 255};
        if (sceneSprite_ == "MG100") {
            // Hotel: arco HOTEL + logo UMS-PINK e nome/logo, fica.
            // Placa esquerda 休憩/宿泊 (descanso/pernoite), face
            // creme x58-92 y128-172, leve perspectiva; tracos de
            // preco entre as linhas ficam.
            // Sonda por contagem (medido: creme 931 no sprite;
            // ponto isolado cai em tinta/transparente).
            if (near(62, 140, kCream) &&
                countColor(58, 128, 93, 173, kCream) > 400) {
                signText(Quad{{{63, 129}, {92, 131}, {92, 146},
                               {63, 144}}},
                         Quad{{{59, 129}, {92, 131}, {92, 147},
                               {59, 145}}},
                         kCream, kSignBrown, "DESCANSO", 2,
                         {kCream, kSignBrown, kTan, kWhite},
                         presentedAt(62, 140), presentedAt(77, 140));
                signText(Quad{{{63, 150}, {92, 152}, {92, 167},
                               {63, 165}}},
                         Quad{{{59, 150}, {92, 152}, {92, 168},
                               {59, 166}}},
                         kCream, kSignBrown, "PERNOITE", 2,
                         {kCream, kSignBrown, kTan, kWhite},
                         presentedAt(62, 140), presentedAt(77, 140));
            }
            // Placa direita プレゼントSHOP (loja de presentes)
            // sobre o logo UMS-PINK (logo fica); topo inclinado
            // y118->128. Sondas espalhadas: personagem sobre a
            // placa (galeria OUTROS) derruba a deteccao.
            if (near(395, 135, kTan) && near(365, 140, kTan) &&
                near(395, 180, kTan) &&
                countColor(330, 125, 400, 165, kTan) > 900) {
                signText(Quad{{{335, 131}, {396, 142}, {396, 156},
                               {335, 145}}},
                         Quad{{{332, 128}, {399, 139}, {399, 161},
                               {332, 150}}},
                         kTan, kSignBrown, "PRESENTES", 1,
                         {kTan, kSignBrown, kBlack, kCream},
                         presentedAt(365, 140),
                         presentedAt(77, 140));
            }
            // Oval マニアのお店 (loja da mania), coracao fica.
            if (countColor(440, 78, 500, 112, kTan) > 250) {
                signText(Quad{{{444, 81}, {476, 81}, {476, 93},
                               {444, 93}}},
                         Quad{{{442, 80}, {484, 80}, {484, 95},
                               {442, 95}}},
                         kTan, kSignBrown, "LOJA DA", 2,
                         {kTan, kSignBrown, kBlack},
                         presentedAt(472, 88), presentedAt(77, 140));
                signText(Quad{{{444, 94}, {476, 94}, {476, 106},
                               {444, 106}}},
                         Quad{{{442, 93}, {484, 93}, {484, 108},
                               {442, 108}}},
                         kTan, kSignBrown, "MANIA", 2,
                         {kTan, kSignBrown, kBlack},
                         presentedAt(472, 88), presentedAt(77, 140));
            }
        } else if (sceneSprite_ == "CG050") {
            // Faixa diagonal バーゲン (promocao), cortada pelo
            // cabelo: mascara de cores da faixa protege o cabelo
            // e a palavra cabe no trecho visivel.
            const Rgba kBanner{255, 204, 119, 255};
            const Rgba kBannerInk{238, 51, 102, 255};
            if (near(20, 110, kBanner) && near(25, 125, kBanner) &&
                countColor(0, 55, 75, 165, kBannerInk) > 150) {
                signText(Quad{{{2, 112}, {57, 57}, {83, 83},
                               {28, 138}}},
                         Quad{{{-40, 90}, {64, 16}, {112, 64},
                               {0, 190}}},
                         kBanner, kBannerInk,
                         "PROMO\xc7\xc3O", 2,
                         {kBanner, kBannerInk,
                          Rgba{255, 221, 204, 255},
                          Rgba{170, 102, 85, 255}},
                         presentedAt(20, 110), presentedAt(57, 71));
            }
        } else if (sceneSprite_ == "BG060") {
            // CARD na ranhura do aparelho, diagonal ~40 graus;
            // seta vermelha e ranhura ficam.
            const Rgba kCardBg{255, 204, 187, 255};
            const Rgba kCardInk{85, 85, 102, 255};
            if (near(350, 180, Rgba{102, 153, 119, 255}) &&
                near(430, 250, kCardBg) &&
                countColor(390, 205, 450, 260, kCardBg) > 200) {
                signText(Quad{{{394, 211}, {444, 241}, {438, 253},
                               {388, 223}}},
                         Quad{{{392, 209}, {446, 239}, {440, 255},
                               {386, 225}}},
                         kCardBg, kCardInk, "CART\xc3O", 1,
                         {kCardBg, kWhite, kCardInk, kBlack,
                          Rgba{102, 102, 119, 255},
                          Rgba{255, 204, 119, 255}},
                         presentedAt(430, 250),
                         presentedAt(425, 235));
            }
        }
    }
    // Blackjack da loja dos fundos (membro SHOP): mesa BJ_BG
    // copiada para dst 8,8 (512x288) com a caixa WIN POINT
    // (interior preto x31-112, y120-183; numeros a direita e
    // embaixo ficam intactos) e os baloes do atlas TRUMP2
    // (120x96 em dst 8,16 e dst 8,192: WIN! src 344,8,
    // LOSE src 472,8, DRAW src 344,112; na vitoria WIN! embaixo
    // e LOSE em cima, na derrota invertidos, no empate DRAW nos
    // dois). Deteccao pela mesa verde + moldura/interior da caixa
    // e, em cada balao, pela cor da tinta do rotulo (vermelho
    // WIN!, azul LOSE, salmao DRAW), medida nas capturas da rota
    // legitima agenda SHOPPING -> back streets -> play a game.
    const Rgba kTableGreen{102, 153, 119, 255};
    if (countColor(400, 20, 510, 280, kTableGreen) > 20000 &&
        near(60, 124, kPeach) && near(26, 150, kSalmon) &&
        countColor(32, 128, 84, 160, kBlack) > 800 &&
        countColor(32, 128, 84, 160, kWhite) > 200) {
        label(31, 126, 54, 34, kBlack, kWhite, "PONTOS", kWhite,
              true);
        // O T de POINT vai ate x98, abaixo dos digitos.
        label(85, 144, 22, 16, kBlack, kWhite, "", kWhite, true);
        const Rgba kWinRed{238, 51, 102, 255};
        const Rgba kLoseBlue{68, 85, 119, 255};
        for (int dstY : {16, 192}) {
            const int white =
                countColor(28, dstY + 36, 108, dstY + 60, kWhite);
            if (white < 900) continue;
            const int red =
                countColor(28, dstY + 36, 108, dstY + 60, kWinRed);
            const int blue =
                countColor(28, dstY + 36, 108, dstY + 60, kLoseBlue);
            const int salmon =
                countColor(28, dstY + 36, 108, dstY + 60, kSalmon);
            if (red > 50) {
                label(28, dstY + 36, 80, 24, kWhite, kSalmon,
                      "VENCEU!", kWinRed, true);
            } else if (blue > 50) {
                label(28, dstY + 36, 80, 24, kWhite,
                      Rgba{119, 102, 238, 255},
                      "PERDEU", kLoseBlue, true);
            } else if (salmon > 150) {
                label(28, dstY + 36, 80, 24, kWhite, kSalmon,
                      "EMPATE", Rgba{170, 85, 51, 255}, true);
            }
        }
    }
    applyPalette();
    return out;
}

uint64_t RenderService::frameHash() const {
    // Hash do frame apresentado (paleta + sobreposicao PT), nao
    // da screen interna: tom de noite muda o hash mesmo sem
    // nenhum pixel RGBA novo ser desenhado.
    const Surface presented = presentedFrame();
    uint64_t hash = 1469598103934665603ull;
    for (const Rgba& c : presented.px) {
        for (uint8_t byte : {c.r, c.g, c.b, c.a}) {
            hash ^= byte;
            hash *= 1099511628211ull;
        }
    }
    return hash;
}

std::vector<uint8_t> RenderService::pngBytes() const {
    const Surface presented = presentedFrame();
    std::vector<uint8_t> raw;
    raw.reserve(size_t(screen_.h) * (1 + size_t(screen_.w) * 3));
    for (int y = 0; y < screen_.h; ++y) {
        raw.push_back(0);  // filtro none
        for (int x = 0; x < screen_.w; ++x) {
            const Rgba c = presented.px[size_t(y) * screen_.w + x];
            raw.push_back(c.r);
            raw.push_back(c.g);
            raw.push_back(c.b);
        }
    }
    // zlib com blocos stored (sem compressão): determinístico e simples.
    std::vector<uint8_t> idat = {0x78, 0x01};
    size_t pos = 0;
    while (pos < raw.size()) {
        const size_t chunk = std::min<size_t>(65535, raw.size() - pos);
        const bool last = pos + chunk == raw.size();
        idat.push_back(last ? 1 : 0);
        idat.push_back(uint8_t(chunk));
        idat.push_back(uint8_t(chunk >> 8));
        const uint16_t nlen = uint16_t(~uint16_t(chunk));
        idat.push_back(uint8_t(nlen));
        idat.push_back(uint8_t(nlen >> 8));
        idat.insert(idat.end(), raw.begin() + pos, raw.begin() + pos + chunk);
        pos += chunk;
    }
    putBe32(idat, adler32(raw.data(), raw.size()));

    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    std::vector<uint8_t> ihdr;
    putBe32(ihdr, uint32_t(screen_.w));
    putBe32(ihdr, uint32_t(screen_.h));
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});  // 8 bits, RGB
    pngChunk(png, "IHDR", ihdr);
    pngChunk(png, "IDAT", idat);
    pngChunk(png, "IEND", {});
    return png;
}

bool RenderService::writePng(const std::string& path) const {
    const auto bytes = pngBytes();
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(bytes.data()),
              std::streamsize(bytes.size()));
    return bool(out);
}

