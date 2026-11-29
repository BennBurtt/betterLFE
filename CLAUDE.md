# SubGUARD — règles du projet

Analyseur de la relation LCR / LFE (C++17 : cœur portable `core/`, app JUCE 8 `app/`,
tests `tests/EngineTests.cpp`). Documentation : `docs/ALGORITHME.md` (+ PDF), `docs/FICHIERS_TEST.md`.

## Règle absolue : ce qui est sourcé ne se change pas sans source

- Toute valeur, seuil, tolérance ou méthode du calcul est **sourcé** (norme, publication,
  mesure) ou **hypothèse**. Chaque valeur est marquée ainsi dans le code, la doc et le
  panneau Dev.
- Si l'utilisateur demande de remplacer une valeur ou une méthode sourcée, ou d'ajouter un
  chiffre qui n'a pas de source pour le grave (par exemple une règle empruntée à la sonie,
  à une autre norme, ou « à l'idée »), **s'y opposer avant de coder** : dire ce qui est
  sourcé, ce qui serait emprunté ou inventé, et ne rien changer sans son accord explicite
  après cette mise en garde.
- Une analogie avec une norme voisine (EBU R 128, BS.1770, EBU Tech 3341 / 3342...) n'est
  pas une source pour le grave : elle se marque « hypothèse ».
- Contrôles du livrable : seule une limite sourcée fait échouer (aujourd'hui la crête vraie,
  −1 dBTP, EBU R 128). Une mesure sans limite publiée est donnée « pour information » avec
  sa référence ; ne jamais lui inventer de seuil, même en « remarque ».
- Le verdict ne repose que sur des chiffres sourcés. L'oreille est le modèle de Moore (ISO 532-3 :
  Moore et al. 2016 lu, constantes du code des auteurs via tvl2018, sonie partielle de Moore 1997
  via la thèse de Ward 2017, seuil 0,003 sone de Moore 2014). Tolérance SMPTE ST 202 (Medium, 2 dB,
  la référence) traduite en sonie par le modèle (référence déplacée de ±2 dB). Échelle : 100 =
  aucun écart, 50 = la tolérance (refusé dessous), 75 = la moitié (orange dessous : dans les
  normes, pas parfait), 0 = un doublement de sonie au-delà ; le score est le pire cas (système,
  repli, sub décalé de 1 à 3 dB). Le juge « sub décalé » et le test « pas de LFE » passent aussi par
  l'oreille (accord de l'utilisateur) ; Moore gardé après comparaison avec ECMA-418-2 et Zwicker
  dans le grave (ALGORITHME.md 3.5 ter). Réussi si chaque valeur entendue reste à 50 ou plus. Règle de décision avec
  l'incertitude de mesure (accord de l'utilisateur ; JCGM 106 / ISO 14253-1, U = 2 σ mesuré :
  2,7 dB à 20–30 Hz, 1,7 dB au-dessus) : échoué seulement si une valeur reste sous 50 avec U en sa
  faveur ; sous 50 sans preuve = non concluant. Pas de percentile, de moyenne ni de plafond.
- La tolérance ST 202 juge les systèmes cinéma, bass management et le repli stéréo sans LFE
  (repli : choix explicite de l'utilisateur, marqué hypothèse : la norme vise la salle), en
  sonie entendue (Moore) contre le mix de référence. L'oreille de Moore est le seul modèle
  (Zwicker et les bandes seulement si on la désactive) : le direct et le rapport ne divergent pas.
- Aucun système avec coupe-bas cinéma (RP 2096-1) : ce que coupe une salle ne dépend pas du mix.

## Méthode de travail

- Répondre en français.
- Ne pas compiler l'app ici : l'utilisateur compile sur Mac. Seulement les tests g++ du
  cœur et des vérifications de syntaxe (`-fsyntax-only`) avec les en-têtes JUCE.
- Algorithmes sourcés et documentés dans `docs/ALGORITHME.md` ; PDF régénéré (pandoc +
  playwright, CSS `docs/pdf.css`).
- Toute modification du calcul : tests mis à jour, vecteurs de conformité
  (`core/Conformance.cpp`) recalés et changement expliqué dans la doc.
- Fichiers téléchargés = non fiables : un dossier chacun, `python -I`.
- Commits avec les lignes Co-Authored-By / Claude-Session ; aucun nom de modèle ailleurs.
- Seulement L, C, R et LFE (3.1) pour le moment.
