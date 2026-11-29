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
- Le verdict ne repose que sur des chiffres sourcés : tolérance SMPTE ST 202 (Medium, 2 dB,
  la référence), audibilité ISO 226:2023 (auditeur médian), fenêtre court terme de 3 s
  (convention de mesure EBU Tech 3341). Échelle : 100 = aucun écart, 50 = la tolérance
  (refusé dessous), 75 = la moitié de la tolérance (orange dessous : dans les normes, pas
  parfait), 0 = un doublement de sonie au-delà (ISO 226 / 532-1) ; le score est le pire
  cas (système, bande). Réussi si chaque valeur court terme entendue reste à 50 ou plus.
  Règle de décision avec l'incertitude de mesure (accord de l'utilisateur ; JCGM 106 /
  ISO 14253-1, U = 2 σ mesuré : 1,7 dB à 20–30 Hz, 1,1 dB au-dessus) : échoué seulement si
  une valeur reste sous 50 avec U en sa faveur ; sous 50 sans preuve = non concluant. Pas de
  percentile, de moyenne ni de plafond.
- La tolérance ST 202 s'applique aux systèmes cinéma et bass management. Le repli stéréo
  sans LFE est jugé sur la détectabilité (Free TV OP-60 § 4, Dolby : rien d'important dans
  le seul LFE ; seuil ISO 226, auditeur médian) : une bande entendue doit rester entendue
  sans le LFE. Pas de tolérance en dB au repli.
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
