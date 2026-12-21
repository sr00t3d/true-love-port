// Gerado por tools/gen_ptbr_full_text.py a partir de
// lang/pt-br-propria/encurtados.tsv (secao 66). Nao editar
// a mao: corrija a fonte/FIXES e regenere.
//
// Camada de texto completo da traducao PT-BR propria: os
// 229 corpos encurtados por capacidade (secao 55) sao
// substituidos SO na exibicao, chaveados por membro+pc e
// conferidos contra o texto encurtado esperado. Script,
// SAVE, placeholders, falante e coordenadas nao mudam;
// ingles/alemao/SekaiVN nunca casam o texto esperado.
#pragma once

#include <cstddef>

struct PtbrFullText {
    const char* member;    // sem .DAT, como no VmStep
    unsigned pc;           // pc da instrucao 0x70/0x71
    const char* expected;  // texto encurtado no Datebr
    const char* full;      // versao completa (Latin-1)
};

inline constexpr PtbrFullText kPtbrFullText[] = {
    {"701", 0x1817, "ent\xe3o, por favor, {CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, ficarei grato e emprestarei o jogo tamb\xe9m.\"", "ent\xe3o, por favor, {CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, ficarei grato e emprestarei o jogo a voc\xea tamb\xe9m.\""},  // 0x70
    {"710", 0x578, "Por qu\xea?", "\"Por qu\xea?\""},  // 0x70
    {"728822", 0x22a, "Por qu\xea?", "\"Por qu\xea?\""},  // 0x70
    {"801815", 0x7cf, "Por qu\xea?", "\"Por qu\xea?\""},  // 0x70
    {"810", 0x320f, "Minha vida?", "\"Minha vida?\""},  // 0x70
    {"810820", 0x27e, "\"Hehe! Falei com Kattchan.\"", "\"Hehe! Perguntei a Kattchan.\""},  // 0x70
    {"810820", 0x11b2, "\"F\xfaria ultra-gato!\"", "\"Tempestade ultra-gato!\""},  // 0x70
    {"810820", 0x1849, "\"..Kattchan t\xe1 estranho ultimamente..\"", "\"...Kattchan t\xe1 estranho ultimamente...\""},  // 0x70
    {"815", 0x9c2, "\"N\xe3o sigo! Passeio!\"", "\"N\xe3o \xe9 perseguir! \xc9 passear!\""},  // 0x70
    {"815", 0x18a8, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, \xe9 a escada do corredor!\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, isso \xe9 a escada do corredor!\""},  // 0x70
    {"816825", 0x78d, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}...aposto ficou excitado.\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}...aposto que ficou excitado.\""},  // 0x70
    {"817", 0x10b8, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, por favor\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, por favor.\""},  // 0x70
    {"817", 0x304c, "biblioteca", "[biblioteca]"},  // 0x71
    {"817828", 0x408, "Por qu\xea?", "\"Por qu\xea?\""},  // 0x70
    {"818", 0x119, "\"Peguei resfriado....tosse tosse!!\"", "\"Peguei resfriado.....tosse tosse!!\""},  // 0x70
    {"818", 0x30d, "\"Falei com Kameo.\"", "\"Perguntei a Kameo.\""},  // 0x70
    {"818830", 0x950, "\"Ah! Droga...espera!!\"", "\"Ah! Droga....espera!!\""},  // 0x70
    {"818830", 0xa9b, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}! Espera a\xed!\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}! Aguenta firme!\""},  // 0x70
    {"818830", 0xffc, "\"lambe lambe...\"", "\"lambe lambe lambe\""},  // 0x70
    {"818830", 0x10a4, "lambe lambe...beijo beijo", "lambe lambe lambe...beijo beijo"},  // 0x70
    {"818830", 0x10f6, "lambe lambe lambe...!", "lambe lambe lambe....!"},  // 0x70
    {"818830", 0x133c, "\"Penso em voc\xea h\xe1 muito tempo...\"", "\"Voc\xea est\xe1 nos meus pensamentos h\xe1 muito tempo...\""},  // 0x70
    {"818830", 0x1701, "Deslizei l\xedngua na boca dela", "Deslizei minha l\xedngua pra dentro da boca dela"},  // 0x70
    {"818830", 0x1984, "lambe lambe...beijo..beijo", "lambe lambe lambe...beijo..beijo"},  // 0x70
    {"818830", 0x1a02, "lambe lambe...beijo beijo", "lambe lambe lambe....beijo beijo"},  // 0x70
    {"818830", 0x1c22, "\"hum, nham...lambe lambe lambe.\"", "\"hum, nham nham...lambe lambe lambe.\""},  // 0x70
    {"818830", 0x1f72, "lambe lambe...beijo beijo", "lambe lambe lambe...beijo beijo"},  // 0x70
    {"818830", 0x1fc1, "lambe lambe..lambe lambe", "lambe lambe ...lambe lambe"},  // 0x70
    {"818830", 0x2078, "chupa..chupa..chupa!", "chupa..chupa...chupa!"},  // 0x70
    {"818830", 0x20cd, "chupa..chupa..chupa!", "chupa..chupa...chupa!"},  // 0x70
    {"818830", 0x2321, "ela se arrasta como beb\xea engatinhando", "ela se arrasta pra frente como beb\xea engatinhando"},  // 0x71
    {"818830", 0x25d7, "ela engatinha de novo", "ela engatinha pra frente outra vez"},  // 0x71
    {"818830", 0x2778, "\"Est\xe1 t\xe3o...quente! ..Em mim.\"", "\"Est\xe1 t\xe3o...quente! ..Dentro de mim.\""},  // 0x71
    {"818830", 0x28d4, "\"(risada)...para!\"", "\"(risada)...para com isso\""},  // 0x71
    {"818830", 0x296d, "movi devagar, vai e vem", "movi devagar pra frente e pra tr\xe1s"},  // 0x71
    {"818830", 0x2de9, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}...se arrepende de ter feito comigo?\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}... voc\xea se arrepende de ter feito comigo?\""},  // 0x70
    {"818830", 0x2e5e, "...\xf3timo.", "\"...que bom.\""},  // 0x70
    {"818830", 0x2efd, "(ops, magoei ela?)", "(ops, ser\xe1 que magoei ela)"},  // 0x70
    {"818830", 0x2fb8, "\"...nada de volta?\"", "\"...consegue nadar de volta?\""},  // 0x70
    {"818830", 0x305a, "\"Espero que n\xe3o seja lama.\"", "\"Espero que n\xe3o seja de lama.\""},  // 0x70
    {"818830", 0x3140, "\"Te levo pra casa.\"", "\"Te acompanho at\xe9 em casa.\""},  // 0x70
    {"820831", 0x116, "Mikisaki me notou e veio at\xe9 mim", "Mikisaki me notou e veio em minha dire\xe7\xe3o"},  // 0x70
    {"821", 0x2ca, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}..... Voc\xea gosta da Arisa?\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}...... Voc\xea gosta da Arisa?.\""},  // 0x70
    {"821", 0x3de, "\"......\xc9, mais ou menos.\"", "\".......\xc9, mais ou menos.\""},  // 0x70
    {"824", 0x199, "\"Bem-vindo! Entre!\"", "\"Bem-vindo! Entre, por favor.\""},  // 0x70
    {"824", 0x44d, "rosto da Miyuki ficou vermelho", "rosto da Miyuki ficou todo vermelho"},  // 0x70
    {"824", 0x479, "\"Queria que trouxesse 'shorts' de verdade?\"", "\"Queria que trouxesse um 'shorts' de verdade?\""},  // 0x70
    {"824", 0x692, "\"O qu\xea...agora?\"", "\"O qu\xea....agora?\""},  // 0x70
    {"824", 0x74b, "\"N\xe3o...n\xe3o deixo fazer isso.\"", "\"N\xe3o...n\xe3o posso deixar fazer isso.\""},  // 0x70
    {"824", 0x828, "\"O melhor lugar pra shorts \xe9 a loja de esportes.\"", "\"O melhor lugar pra shorts \xe9 aquela loja de esportes.\""},  // 0x70
    {"824", 0x8b4, "\"Parecemos namorados.\"", "\"Parece que somos namorados.\""},  // 0x70
    {"824", 0x947, "\"Vamos nesta loja.\"", "\"Vamos tentar esta loja.\""},  // 0x70
    {"824", 0xa61, "\"Sou estranha.\"", "\"Sou meio estranha.\""},  // 0x70
    {"824", 0xb7a, "Por que n\xe3o mostra lugares favoritos da pr\xf3xima vez?", "\"Por que n\xe3o me mostra seus lugares favoritos da pr\xf3xima vez?\""},  // 0x70
    {"824", 0xbf8, "\"Gosto de lugares sem interesse.\"", "\"Gosto de lugares que n\xe3o s\xe3o interessantes.\""},  // 0x70
    {"824", 0xd0f, "(ela ficou vermelha e calada)", "(ela ficou toda vermelha e calada)"},  // 0x70
    {"824", 0xd9b, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, estes tamb\xe9m s\xe3o bons.\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, acho que estes tamb\xe9m s\xe3o bons.\""},  // 0x70
    {"824", 0xe8d, "(ah....!! droga, falta dinheiro)", "(ah....!! droga, n\xe3o tenho dinheiro suficiente)"},  // 0x70
    {"824", 0xee4, "\"Hahahaha....Miyuki, falta dinheiro...\"", "\"Hahahaha....Miyuki, n\xe3o tenho dinheiro suficiente...\""},  // 0x70
    {"824", 0x12bd, "\"Da pr\xf3xima vez, encontro de verdade.\"", "\"Da pr\xf3xima vez ser\xe1 encontro de verdade.\""},  // 0x70
    {"824", 0x135b, "Tchau tchau.", "\"T\xe1, tchau tchau.\""},  // 0x70
    {"825", 0x4c3, "\"Ent\xe3o modela pra mim no pr\xf3ximo domingo?\"", "\"Ent\xe3o pode modelar pra mim no pr\xf3ximo domingo?\""},  // 0x70
    {"825", 0x525, "\"...e se n\xe3o se importar, queria visitar seu quarto.\"", "\"...e se n\xe3o se importar, gostaria de visitar seu quarto.\""},  // 0x70
    {"825", 0x6c7, "ou preocupados)", "ou at\xe9 preocupados)"},  // 0x70
    {"825", 0x80a, "frente ao pr\xe9" "dio", "frente ao apartamento"},  // 0x71
    {"825", 0x888, "Ent\xe3o mora num pr\xe9" "dio", "\"Ent\xe3o mora num apartamento\""},  // 0x70
    {"825", 0xc59, "Tchau outra vez.", "\"T\xe1....tchau outra vez.\""},  // 0x70
    {"826", 0x2df, "provas acabam", "provas terminam"},  // 0x70
    {"826", 0xb8e, "(sim, isso)", "(sim, exatamente)"},  // 0x70
    {"826", 0xbab, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, gosta de mim, n\xe3o gosta?\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, voc\xea gosta de mim, n\xe3o gosta?\""},  // 0x70
    {"826", 0xca3, "frente ao parque", "em frente ao parque"},  // 0x71
    {"826", 0xf2a, "\"N\xe3o ...n\xe3o encheu de jeito nenhum.\"", "\"N\xe3o ...n\xe3o ficou cheio de jeito nenhum.\""},  // 0x70
    {"826", 0x1548, "[Parar a Mikae]", "[Tenho que parar a Mikae]"},  // 0x71
    {"827830", 0x1db, "Gra\xe7" "as a Deus!", "\"Ah! Gra\xe7" "as a Deus!\""},  // 0x70
    {"827830", 0x29a, "Arisa pulou at\xe9 mim", "Arisa pulou em minha dire\xe7\xe3o"},  // 0x70
    {"827830", 0x346, "Ooh!! Se n\xe3o entrar, fico molhada!! Nem pensar!", "\"Ooh!! Mas se n\xe3o entrar, fico toda molhada!! Nem pensar!\""},  // 0x70
    {"827830", 0x465, "\"urgh...t\xf4 encharcada.\"", "\"urgh...estou encharcada.\""},  // 0x70
    {"827830", 0x79b, "frente ao pr\xe9" "dio", "frente ao apartamento"},  // 0x71
    {"827830", 0xa95, "Que \xe9 'olha pra mim'?", "\"O que \xe9 'olha pra mim'?\""},  // 0x70
    {"827830", 0xd1c, "\"Mas...n\xe3o fa\xe7o isso.\"", "\"Mas...n\xe3o posso fazer isso.\""},  // 0x70
    {"827830", 0xebc, "frente ao pr\xe9" "dio", "frente ao apartamento"},  // 0x71
    {"827830", 0xed6, "(suspiro...)", "(suspiro....)"},  // 0x70
    {"827830", 0x1077, "(quarto...nem pensar)", "(meu quarto....nem pensar)"},  // 0x70
    {"827830", 0x13b7, "(droga! ela viu minha revista 'de dormir')", "(droga! ela viu minha revista de 'leitura de dormir')"},  // 0x70
    {"827830", 0x151d, "\"Gosto de voc\xea, {CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}\"", "\"Eu gosto de voc\xea, {CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}.\""},  // 0x70
    {"827830", 0x165e, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}... tem outra de quem voc\xea gosta...?\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}... tem outra pessoa de quem voc\xea gosta...?\""},  // 0x70
    {"827830", 0x17d2, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}.... tem outra de quem voc\xea gosta...?\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}.... tem outra pessoa de quem voc\xea gosta...?\""},  // 0x70
    {"827830", 0x1a37, "(ela \xe9...magrinha)", "(ela \xe9...t\xe3o magrinha)"},  // 0x70
    {"827830", 0x1b74, "\"N\xe3o olha...para eles.\"", "\"N\xe3o fica olhando...para eles.\""},  // 0x70
    {"827830", 0x1b9c, "Acariciei eles beijando a ponta", "Acariciei eles enquanto beijava a ponta"},  // 0x70
    {"827830", 0x1cc8, "Deslizei m\xe3o direita na calcinha", "Deslizei a m\xe3o direita pra dentro da calcinha dela"},  // 0x70
    {"827830", 0x1f92, "lambe lambe...", "lambe lambe lambe"},  // 0x70
    {"827830", 0x2191, "\"....tem formato engra\xe7" "ado...\"", "\".....tem formato engra\xe7" "ado...\""},  // 0x70
    {"827830", 0x2556, "\"Naquela revista....dizia que homens gostam disso.\"", "\"Naquela revista....dizia que homens gostam que fa\xe7" "am isso.\""},  // 0x70
    {"827830", 0x25da, "pra cima e pra baixo com a l\xedngua, sem parar", "para cima e para baixo com a l\xedngua, sem parar"},  // 0x70
    {"827830", 0x26a2, "\"Fa\xe7o tudo por voc\xea...\"", "\"Fa\xe7o qualquer coisa por voc\xea...\""},  // 0x70
    {"827830", 0x302c, "Divertido!", "\"Isso \xe9 divertido!\""},  // 0x70
    {"827830", 0x327d, "[abra\xe7" "a Arisa]", "[abra\xe7" "ar Arisa]"},  // 0x71
    {"831", 0xfe, "\"T\xe1 na hora de ela chegar.\"", "\"T\xe1 quase na hora de ela chegar.\""},  // 0x70
    {"831", 0x672, "(...ele t\xe1 em todo lugar...quem \xe9?)", "(...ele t\xe1 em todo lugar...quem \xe9 ele?)"},  // 0x70
    {"831", 0xafb, "Miyuki ficou vermelha", "Miyuki ficou toda vermelha"},  // 0x70
    {"831", 0xbdf, "Miyuki ficou vermelha", "Miyuki ficou toda vermelha"},  // 0x70
    {"831", 0xdb6, "\"T\xf4 pronto.\"", "\"Estou pronto.\""},  // 0x70
    {"831", 0xf8e, "\"Isso \xe9 ....exatamente.\"", "\"Isso \xe9 ....exatamente isso.\""},  // 0x70
    {"831", 0x1189, "(....t\xf4 ficando cansado....)", "(....estou ficando cansado....)"},  // 0x70
    {"831", 0x11e0, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}! Pode relaxar a parte de cima do corpo.\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}! Voc\xea pode relaxar a parte de cima do corpo.\""},  // 0x70
    {"831", 0x1294, "(ufa....gra\xe7" "as a Deus)", "(ufa.....gra\xe7" "as a Deus)"},  // 0x70
    {"831", 0x12b7, "Miyuki olha minha parte de baixo s\xe9ria", "Miyuki t\xe1 olhando minha parte de baixo seriamente"},  // 0x70
    {"831", 0x1334, "5 minutos passam", "5 minutos se passam"},  // 0x70
    {"831", 0x13ab, "\"....posso chegar mais perto?\"", "\"....se importa se chegar mais perto?\""},  // 0x70
    {"831", 0x13fd, "Miyuki chegou perto", "Miyuki chegou mais perto"},  // 0x70
    {"831", 0x1472, "\"Acho que ela teria ci\xfames.\"", "\"Acho que ela ficaria com ci\xfames.\""},  // 0x70
    {"831", 0x14a0, "\"Quem teria?\"", "\"Quem ficaria?\""},  // 0x70
    {"831", 0x1603, "\"Nossa rela\xe7\xe3o \xe9 meio estranha.\"", "\"Devo dizer que nossa rela\xe7\xe3o \xe9 meio estranha.\""},  // 0x70
    {"831", 0x1756, "Por qu\xea?", "\"Por qu\xea?\""},  // 0x70
    {"831", 0x17dd, "\"Tamb\xe9m tenho pensamentos sujos...\"", "\"Tamb\xe9m tenho muitos pensamentos sujos...\""},  // 0x70
    {"831", 0x1a66, "...embora tenha dito isso, olhos fixos na minha virilha", "...embora tenha dito isso, os olhos tavam fixos na minha virilha"},  // 0x70
    {"831", 0x1b74, "\"Pergunta.\"", "\"Pode perguntar.\""},  // 0x70
    {"831", 0x1c0c, "\"...por que ela ....fica grande...?\"", "\"...por que ela ....fica t\xe3o grande...?\""},  // 0x70
    {"831", 0x1cd6, "....n\xe3o sou boa o bastante?", "\"Eu ....n\xe3o sou boa o bastante?\""},  // 0x70
    {"831", 0x1db7, "respira\xe7\xe3o faz c\xf3" "cegas na coxa", "a respira\xe7\xe3o dela faz c\xf3" "cegas na minha coxa"},  // 0x70
    {"831", 0x1e11, "meu p\xeanis pulou", "meu p\xeanis pulou pra cima"},  // 0x70
    {"831", 0x1ebb, "Me curvei sem perceber", "Me curvei pra frente sem perceber"},  // 0x70
    {"831", 0x1fd4, "\"Homens sentem tanta dor quando t\xe1 grande?\"", "\"Os homens sempre sentem tanta dor quando t\xe1 grande?\""},  // 0x70
    {"831", 0x209e, "(n\xe3o posso pedir pra ela aliviar para mim)", "(de jeito nenhum posso pedir pra ela aliviar para mim)"},  // 0x70
    {"831", 0x2141, "\"Por favor mostra.\"", "\"Por favor, mostra.\""},  // 0x70
    {"831", 0x23ef, "esfrega esfrega....(risada)", "esfrega esfrega esfrega....(risada)"},  // 0x70
    {"831", 0x2632, "Empurrei Miyuki", "Empurrei Miyuki pra baixo"},  // 0x70
    {"831", 0x26e8, "\"Miyuki! N\xe3o consigo me controlar!\"", "\"Miyuki! Eu...n\xe3o consigo me controlar!\""},  // 0x70
    {"831", 0x28de, "Por favor, seja gentil.", "\"Por favor....seja gentil.\""},  // 0x70
    {"831", 0x2f60, "\"T\xf4 t\xedmida...\"", "\"Estou t\xedmida...\""},  // 0x70
    {"831", 0x3043, "\"...n..n\xe3o eu...\"", "\"...n..n\xe3o, eu...\""},  // 0x70
    {"831", 0x331f, "\"...{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}...desculpe.... n\xe3o posso...\"", "\"...{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}...desculpe.... n\xe3o consigo...\""},  // 0x70
    {"831", 0x3591, "dedos brancos iam pra cima e pra baixo, friccionando e me provocando", "os dedos brancos dela se moviam pra cima e pra baixo, friccionando e me provocando"},  // 0x70
    {"831", 0x35e1, "meu cora\xe7\xe3o se estendeu a ela enquanto ela se esfor\xe7" "ava em algo novo pra ela", "meu cora\xe7\xe3o se estendeu a ela enquanto ela se esfor\xe7" "ava em algo que n\xe3o tava acostumada a fazer"},  // 0x70
    {"831", 0x3689, "ela assentiu calada", "ela assentiu em sil\xeancio"},  // 0x70
    {"831", 0x3961, "\"N\xe3o...por favor n\xe3o para...\"", "\"N\xe3o...por favor, n\xe3o para...\""},  // 0x71
    {"831", 0x3abe, "\"Ah! T\xf4 enlouquecendo...\"", "\"Ah! Estou enlouquecendo...\""},  // 0x71
    {"831", 0x3ae4, "Senti a mente ficando em branco...", "Senti minha mente ficando em branco..."},  // 0x71
    {"831", 0x40bb, "frente ao pr\xe9" "dio", "frente ao apartamento"},  // 0x71
    {"831", 0x42d5, "Mayumi t\xe1 preocupada", "Mayumi parece preocupada"},  // 0x70
    {"831", 0x42f6, "'Aquilo' era seu...", "\"Ent\xe3o 'aquilo' era seu...\""},  // 0x70
    {"831", 0x4485, "\"Acredito em ti.\"", "\"Acredito em voc\xea.\""},  // 0x70
    {"831", 0x44e2, "\"Quero crer em voc\xea, mas...\"", "\"Quero acreditar em voc\xea, mas...\""},  // 0x70
    {"831", 0x453d, "Estou com sua calcinha...n\xe3o se preocupe,n\xe3o contei ningu\xe9m.", "\"Estou com sua calcinha...n\xe3o se preocupe, n\xe3o contei a ningu\xe9m.\""},  // 0x70
    {"831", 0x461f, "\"S\xe9rio? Gra\xe7" "as a Deus..\"", "\"S\xe9rio? Gra\xe7" "as a Deus...\""},  // 0x70
    {"831", 0x46f1, "Nem a pau!", "\"Nem pensar!\""},  // 0x70
    {"831", 0x4709, "E por qu\xea?!", "\"O qu\xea! Por qu\xea?\""},  // 0x70
    {"831", 0x47e9, "\"Provavelmente se masturbava com ela....pervertido!\"", "\"Provavelmente tava se masturbando com ela....seu pervertido!\""},  // 0x70
    {"831", 0x4a98, "\"...idiota, s\xf3 perguntei.\"", "\"...idiota, s\xf3 tava perguntando.\""},  // 0x70
    {"831", 0x4e38, "(\xe9 assim que garotas pensam...)", "(ent\xe3o \xe9 assim que garotas pensam...)"},  // 0x70
    {"831", 0x5176, "\"Pr\xf3ximo domingo...7 de setembro, \xe0 noite parece bom...parques de divers\xf5" "es s\xe3o bonitos iluminados.\"", "\"Pr\xf3ximo domingo...7 de setembro, \xe0 noite parece bom...parques de divers\xf5" "es s\xe3o bonitos todos iluminados.\""},  // 0x70
    {"831", 0x52b9, "\"Tchau.\"", "\"Tchau tchau.\""},  // 0x70
    {"831", 0x52f5, "(ela t\xe1 sorrindo outra vez...)", "(finalmente ela t\xe1 sorrindo outra vez...)"},  // 0x70
    {"831", 0x5324, "(mal espero domingo, 7 de setembro)", "(mal posso esperar domingo, 7 de setembro)"},  // 0x70
    {"831", 0x552f, "[Creio em voc\xea]", "[Acredito em voc\xea]"},  // 0x71
    {"901", 0x66, "O 2\xba per\xedodo come\xe7" "a hoje.", "\"O segundo per\xedodo come\xe7" "a hoje.\""},  // 0x70
    {"901", 0x1b7, ".....Talvez errei.", "\"......Talvez esteja errado.\""},  // 0x70
    {"901", 0x223, "(ele se foi)", "(ele foi embora)"},  // 0x70
    {"901", 0x429, "Miyuki age estranho.", "\"A Miyuki t\xe1 agindo estranho.\""},  // 0x70
    {"901", 0x5a3, "Deve ser impress\xe3o...tchau.", "\"Talvez seja impress\xe3o minha....tchau.\""},  // 0x70
    {"901", 0x89c, "\"Vou apresentar sua nova colega.\"", "\"Vou apresentar sua nova colega de turma.\""},  // 0x70
    {"901", 0x114e, "frente ao parque", "em frente ao parque"},  // 0x71
    {"901", 0x131b, "\"At\xe9....tchau.\"", "\"At\xe9 mais....tchau.\""},  // 0x70
    {"902", 0x2257, "\"Sim...{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, voc\xea \xe9 gentil...\"", "\"Sim...{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, voc\xea \xe9 t\xe3o gentil...\""},  // 0x70
    {"903", 0x4d4, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}! Apresenta n\xf3s!\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}! Apresenta a gente!\""},  // 0x70
    {"903905", 0x887, "\"(risinho)...{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, \xe9 engra\xe7" "ado.\"", "\"(risinho)...{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, voc\xea \xe9 engra\xe7" "ado.\""},  // 0x70
    {"904", 0x452, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148} disse que ajuda.\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148} disse que pode ajudar.\""},  // 0x70
    {"904", 0x2996, "\"Oh..! {CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}...t\xe1 t\xe3o quente...\"", "\"Oh..! {CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}... voc\xea est\xe1 t\xe3o quente...\""},  // 0x71
    {"904", 0x2f60, "\"...{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, gozou em mim.\"", "\"...{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, voc\xea gozou em mim.\""},  // 0x70
    {"906", 0x8f8, "\"Oh {CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, aposto ningu\xe9m lembra desse mang\xe1\"", "\"Oh, {CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, aposto que ningu\xe9m lembra desse mang\xe1\""},  // 0x70
    {"906", 0x19a5, "\"(ofegante)....{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, viu um ladr\xe3o de calcinhas?\"", "\"(ofegante)....{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, voc\xea viu um ladr\xe3o de calcinhas?\""},  // 0x70
    {"907", 0x1f30, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, beija de novo.\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, me beija de novo.\""},  // 0x70
    {"909913", 0x19ac, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, pergunto outra coisa?\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, posso perguntar mais uma coisa?\""},  // 0x70
    {"913918", 0x131, "\"Profa. Yumi.\"", "\"Professora Yumi.\""},  // 0x70
    {"913918", 0x964, "\"Profa..\"", "\"Professora..\""},  // 0x70
    {"913918", 0x1a80, "Por qu\xea?", "\"Por qu\xea?\""},  // 0x70
    {"913918", 0x25ff, "\"Profa...\"", "\"Professora...\""},  // 0x70
    {"913918", 0x2c71, "\"Profa...\"", "\"Professora...\""},  // 0x70
    {"913918", 0x3192, "\"Profa...\"", "\"Professora...\""},  // 0x70
    {"913918", 0x3bc5, "\"Profa. Yumi!\"", "\"Professora Yumi!\""},  // 0x70
    {"918", 0xcf, "\"Profa.\"", "\"Professora.\""},  // 0x70
    {"922B", 0x7ea, "Fim de semana.", "\"Fim de semana...\""},  // 0x70
    {"927", 0x29f2, "\"Uahhh! {CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}... fiquei com medo... solu\xe7o!\"", "\"Uahhh! {CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}... fiquei com tanto medo... solu\xe7o!\""},  // 0x70
    {"927", 0x3113, "\"Isso mesmo! Toda minha fortuna... {VAR6}00 ienes.\"", "\"Isso mesmo! Toda a minha fortuna... {VAR6}00 ienes.\""},  // 0x70
    {"927", 0x38d4, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, por favor, para\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, por favor, pare...\""},  // 0x70
    {"927", 0x3ee9, "\"Espere...{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}.\"", "\"Por favor, espere...{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}.\""},  // 0x70
    {"927", 0x4473, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}... me abra\xe7" "a forte.\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}... me abrace mais forte.\""},  // 0x70
    {"927", 0x52ce, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}... acho que ...n, n\xe3o.\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}... acho que ...n, n\xe3o..\""},  // 0x70
    {"927", 0x664a, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, tanta coisa houve hoje.\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, tanta coisa aconteceu hoje.\""},  // 0x70
    {"928", 0x3078, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}...me beije...mais.\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}... me beije... mais.\""},  // 0x70
    {"928", 0x3d11, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}...t\xe1...doendo..!\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}... est\xe1... doendo..!\""},  // 0x71
    {"928", 0x482b, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, sobre o encontro hoje...OH!!\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, sobre o encontro de hoje... OH!!\""},  // 0x70
    {"928", 0x49e6, "\"\"...um encontro? ...{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, que porra \xe9 essa?\"", "\"\"...um encontro? ...{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, que porra est\xe1 acontecendo?\""},  // 0x70
    {"928B", 0x31e3, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, por favor, para\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, por favor, pare...\""},  // 0x70
    {"928B", 0x37f6, "\"Espere...{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}.\"", "\"Por favor, espere...{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}.\""},  // 0x70
    {"928B", 0x3d7c, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}...me abra\xe7" "a forte.\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}...me abrace mais forte.\""},  // 0x70
    {"928B", 0x5f6a, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, tanta coisa houve hoje.\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, tanta coisa aconteceu hoje.\""},  // 0x70
    {"CHIEMI", 0x6c0, "Desculpe...pra mim \xe9 dif\xed" "cil.", "\"Desculpe...para mim tamb\xe9m \xe9 dif\xed" "cil.\""},  // 0x70
    {"CHIEMI", 0xb8d, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, como foi a t\xe9" "cnica nova?\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, como foi minha nova t\xe9" "cnica?\""},  // 0x70
    {"ENDING", 0xed, "[design personagens]", "[design de personagem]"},  // 0x71
    {"GLBL1", 0x37, "port\xf5" "es do col\xe9gio", " port\xf5" "es do col\xe9gio  "},  // 0x71
    {"GLBL1", 0x16c, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}....voc\xea t\xe1 meio sarado ultimamente...\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}....voc\xea est\xe1 meio sarado ultimamente...\""},  // 0x70
    {"GLBL2", 0x37, "port\xf5" "es do col\xe9gio", " port\xf5" "es do col\xe9gio  "},  // 0x71
    {"GLBL3", 0x37, "port\xf5" "es do col\xe9gio", " port\xf5" "es do col\xe9gio  "},  // 0x71
    {"GLBL4", 0x37, "port\xf5" "es do col\xe9gio", " port\xf5" "es do col\xe9gio  "},  // 0x71
    {"GLBL5", 0x464, "At\xe9 mais, tchau!", "\"At\xe9 mais! Tchau!\""},  // 0x70
    {"GLBL5", 0x532, "...at\xe9 mais, tchau.", "\"...at\xe9 mais! Tchau.\""},  // 0x70
    {"GOD", 0xb3a, "Qu\xea? Sou deus ocupado?", "\"O qu\xea? Sou um deus ocupado?\""},  // 0x70
    {"MAGIK", 0x68f, "Paga mil ienes!", "\"Pague 1000 ienes.\""},  // 0x70
    {"MAGIK", 0x986, "Paga mil ienes!", "\"Pague 1000 ienes!\""},  // 0x70
    {"MAGIK", 0xea7, "Paga mil ienes!", "\"Pague 1000 ienes!\""},  // 0x70
    {"MAIN", 0x1179, "    meu quarto    ", "    meu quarto     "},  // 0x71
    {"MAIN", 0x14f4, "    meu quarto    ", "    meu quarto     "},  // 0x71
    {"MAIN", 0x7c6f, "    meu quarto    ", "    meu quarto     "},  // 0x71
    {"MAIN", 0x91b6, "\"Ei {CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, o que t\xe1 fazendo?\"", "\"Ei {CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, o que voc\xea est\xe1 fazendo?\""},  // 0x70
    {"MAIN", 0x926d, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, combina contigo\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, combina com voc\xea.\""},  // 0x70
    {"MENU", 0x2a7, "    meu quarto    ", "    meu quarto     "},  // 0x71
    {"MENU", 0x58a, "ESTUDO", "ESTUDAR"},  // 0x71
    {"MENU", 0xc4e, "ESTUDO", "ESTUDAR"},  // 0x71
    {"MENU", 0xd12, "PAUSA", "DESCANSO"},  // 0x71
    {"MENU", 0xd30, "LABOR", "TRABALHO"},  // 0x71
    {"MIKAE", 0xf5, "frente ao pr\xe9" "dio", "frente ao apartamento"},  // 0x71
    {"MIKAE", 0x4b6, "\"Gosto de voc\xea mas....\"", "\"Gosto de voc\xea mas.....\""},  // 0x70
    {"MIKAE", 0x518, " \"Gosto de voc\xea mas....\"", " \"Gosto de voc\xea mas.....\""},  // 0x70
    {"MIKAE", 0xd77, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148} muito bem! Trazer uma garota linda pra casa no ano novo, estou impressionado!\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148} muito bem! Trazer uma garota linda para casa no ano novo, estou impressionado!\""},  // 0x70
    {"MISAKO", 0xdfd, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}! T\xf4 t\xe3o feliz!\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}! Estou t\xe3o feliz!\""},  // 0x70
    {"RYOKO", 0x131f, "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, o que t\xe1 resmungando consigo mesmo?\"", "\"{CHAR141}{CHAR142}{CHAR143}{CHAR144}{CHAR145}{CHAR146}{CHAR147}{CHAR148}, o que voc\xea est\xe1 resmungando consigo mesmo?\""},  // 0x70
    {"SHOP", 0x36da, "comprar", "[comprar]"},  // 0x71
};

inline constexpr std::size_t kPtbrFullTextCount =
    sizeof(kPtbrFullText) / sizeof(kPtbrFullText[0]);
