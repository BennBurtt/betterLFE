# Algorithme de SubGUARD

Le LCR est toujours la référence : tout est exprimé comme « ce que fait le LFE
par rapport au canal d'écran ». L'analyse porte sur la bande commune aux deux,
de 5 à 190 Hz (affichée de 5 à 150 Hz sur un axe **linéaire** : chaque hertz
a la même largeur, fréquences graduées en haut du spectre et sous la
corrélation ; l'onglet Régie, de 0 à 200 Hz, de même), après filtrage
anti-repliement et décimation vers ~500 Hz.

**Figer l'affichage.** Un clic sur le spectre ou sur la corrélation fige ce
qui est montré : courbes, score, ses explications, carte des systèmes de
lecture et Room Sim. L'analyse et le journal continuent. Un bandeau le dit ;
un nouveau clic reprend.

Tout est calculé sur des rapports ou en énergie logarithmique : les deux
détecteurs se comportent de la même façon de −10 dBFS à −100 dBFS. En dessous
de −100 dBFS pendant 0,5 s, le LFE est tenu pour absent et ses mesures sont
effacées (point 5) : à 85 dB(C), −100 dBFS donne environ 5 dB SPL, inaudible à
toutes les fréquences de la bande. Le silence numérique est écarté.

Deux détecteurs indépendants tournent en parallèle.

## 1. Détecteur global (son tenu)

Répond à : *sur la durée, le LFE est-il lié au canal d'écran, et dans quel sens ?*

1. Spectres et inter-spectres de chaque canal d'écran X et du LFE, par FFT de
   segments fenêtrés (Hann), moyennés dans le temps : méthode de Welch [1].
2. Lissage au tiers d'octave par un noyau compact, puis pour chaque bande :

   | Grandeur | Formule |
   |---|---|
   | Cohérence | `γ² = abs(Sxy)² / (Sxx·Syy)` [2][3] |
   | Phase | `arg(Sxy)` |
   | Corrélation | `c = Re(Sxy) / √(Sxx·Syy)` |
   | Interaction | `s = 2·Re(Sxy) / (Sxx + Syy)` |

   `c` vaut `|γ|·cos(phase)` : +1 même signal en phase, −1 même signal inversé,
   0 décorrélé ou en quadrature. Elle ne dépend pas des niveaux : c'est la
   grandeur jugée par défaut, pour qu'un LFE très bas soit analysé comme un LFE
   fort. Un LFE décorrélé donne `c ≈ 0` quelle que soit sa phase : **la
   corrélation prime sur la phase**.

   `s` est la même grandeur pondérée par l'équilibre des niveaux (option
   « Weigh by level balance ») : la somme X + LFE change de `10·log10(1 + s)` dB.
3. Incertitude. La cohérence estimée sur `K` moyennes indépendantes n'est jamais
   nulle, même pour des signaux sans rapport [2]. `K` vaut la largeur de bande
   multipliée par la durée réellement moyennée ; cette durée est calculée comme
   une taille d'échantillon effective pondérée par l'énergie [4], pour tenir
   compte du fait qu'un son fort qui démarre écrase tout ce qui précède, et de
   la portion de la fenêtre d'analyse réellement occupée par le signal.
   L'écart-type de `c` sous l'hypothèse « signaux sans rapport » est
   `σ = 1/√(2K)`. Les fenêtres se recouvrant de 96 à 99 %, `K` n'est pas un
   nombre de fenêtres mais le produit durée × bande effectives, ce qui tient
   compte de leur dépendance. Vérifié par Monte-Carlo sur des signaux
   indépendants (test « unrelated signals and onsets ») : 0,00 % de fausses
   alertes en son tenu, 0,74 % aux attaques, écart mesuré / σ prévu = 0,93.
4. Alerte quand `|c|` dépasse le seuil choisi **et** `2,5σ`. Trois niveaux, par
   le sélecteur au-dessus du spectre : Soft (0,90), Medium (0,75), Strong
   (0,50, par défaut). En mode « Out of
   phase only », seules les valeurs négatives alertent.
5. Quand le LFE est absent (niveau RMS sous -100 dBFS pendant 0,5 s), tout ce qui
   a été mesuré face à lui est effacé : le calcul repart de zéro au lieu de
   garder la trace d'un son terminé. Un LFE très bas, à −80 dBFS par exemple,
   reste analysé normalement. L'affichage n'est pas effacé pour autant : chaque alerte reste à son
   maximum 1,5 s après sa dernière activité (maintien de crête), puis
   retombe au rythme du réglage « Decay ». Un impact de LFE court suivi d'un
   blanc numérique reste ainsi lisible le temps de lever les yeux (vérifié :
   1 s de LFE puis silence, alerte encore à 1,00 0,9 s après la remise à zéro,
   éteinte 4,5 s après).

   Dans `s`, le LFE est pesé contre **toute la façade** et non contre le seul
   canal comparé (`Sxx` y est remplacé par la puissance de L+C+R quand elle est
   plus grande) : un LFE aussi fort qu'un centre discret, sous un gauche et un
   droit qui portent le grave, compte peu.

Conséquence physique : il faut quelques cycles pour conclure. Un signal commun
est reconnu en 0,5 s au-dessus de 50 Hz, 1,5 s au-dessus de 20 Hz, 3 s
au-dessus de 8 Hz.

## 2. Moteur de transitoires

Répond à : *quand le mix attaque, le LFE attaque-t-il aussi, et au même
instant ?* La référence est le **downmix des canaux d'écran** (Lo + Ro, soit
L + R + 1,414·C), en pleine bande : ce que tout le monde entend, quel que soit
le système. Un événement est produit pour chaque attaque du mix ; il dit si
elle est aussi dans le LFE, et si oui comment le LFE se place.

Les mêmes détecteurs tournent aussi sur **L − R** : une attaque jouée en L et
en R en polarités opposées disparaît du downmix (L + R = 0) mais pas de
L − R ; tout contenu d'écran apparaît dans l'une des deux. Une attaque de
L − R n'est retenue que là où le downmix annule vraiment le grave : énergie
de L − R **sous 200 Hz** (passe-bas Butterworth du 2ᵉ ordre), sur 50 ms, au
moins 6 dB au-dessus de celle du downmix dans la même bande. Seule
l'annulation du grave compte face au LFE, et mesuré en pleine bande, un
centre chargé (dialogues) masquerait l'annulation (vérifié : kick en L et −R
sous un son de 1 kHz fort au centre, 0 attaque trouvée sur 5 en pleine bande,
5 sur 5 sous 200 Hz). L'attaque est alors analysée contre L − R. Sur de la musique ordinaire, rien ne change (mêmes
24 attaques qu'avant) ; un kick en L et R en opposition est trouvé 5 fois sur
5 et le retard de 12 ms du LFE lu exactement (vérifié).

1. **Attaques du mix, pleine bande.** Trois vues du downmix, à la fréquence
   d'échantillonnage d'entrée ; la première qui se déclenche l'emporte (garde réglée par
   « Hold », 150 ms par défaut : un kick, son clic et sa cymbale ne font
   qu'une attaque).
   - *Crêtes au-dessus de 8 kHz* et *crêtes au-dessus de 600 Hz* : la crête
     est relevée par blocs de 1 ms, et une attaque est déclarée quand la crête
     des 12 dernières ms dépasse d'au moins 6 dB (un doublement) la plus haute
     crête des 36 ms précédentes, et d'au moins 4 fois la variation habituelle
     du signal. C'est la détection par crêtes de sous-blocs des codeurs audio
     (AC-3 [18]) et par énergie haute fréquence, comparées dans [21], et le
     test « vallée → crête » d'AudioLib [22] (qui demande un rapport de 1,5 ;
     AC-3 demande 2,5 à sa couche la plus large). Comparer à ce qui précède
     immédiatement, et non à une moyenne longue, permet de voir un charleston
     un quart de seconde après un kick. La vue au-dessus de 8 kHz isole un
     clic ou un charleston de tout le reste.
   - *Énergie des bandes graves* (10–40, 40–150, 150–600 Hz) : l'enveloppe
     d'énergie en dB, lissée sur environ une période, est comparée à son
     niveau récent (0,3 s) : différence relative d'enveloppe [5]. Le seuil
     s'adapte à la bande [6] : au moins 6 dB et au moins 5,5 fois sa
     fluctuation habituelle. Cette vue trouve un boom sans clic.
2. **L'attaque est-elle dans le LFE ?** Le même détecteur d'énergie tourne sur
   le LFE (10–190, 10–30, 30–50, 50–80, 80–190 Hz). L'attaque du mix compte
   comme présente dans le LFE si le LFE a sa propre attaque dans la plage de
   recherche (±250 ms par défaut, réglable), ou si son énergie y monte d'au moins 1 dB avec une forme
   qui ressemble à celle du mix (ressemblance ≥ 0,7).
   Une attaque du LFE est attribuée à l'attaque du mix la plus proche d'elle :
   un charleston placé entre deux kicks ne « prend » pas le LFE du kick voisin.
3. **Retard d'attaque à attaque.** Le début de chaque attaque est l'instant où
   le signal franchit un cinquième du chemin entre ce qui précédait et sa
   crête. La différence entre le début de l'attaque du LFE et celui de
   l'attaque du mix donne un retard grossier (quelques ms), qui **ne demande
   aucune ressemblance** entre les deux sons. C'est lui qui est affiché quand
   le LFE ne porte pas le même son que le mix (envoi très filtré, générateur
   de sous-harmoniques) : « LFE attack late ≈ 196 ms ».
4. **Retard fin et polarité, par corrélation.** Utilisé quand la ressemblance
   dépasse le réglage « Likeness needed for a phase reading » (0,3 par
   défaut). Le mix et le LFE n'ont pas la même
   largeur de bande, et une basse tenue peut sonner dans les deux. Avant de
   les comparer :
   - le mix est ramené à la bande du LFE (8–190 Hz) : on ne compare deux
     observations d'un même événement qu'après leur avoir donné la même
     réponse. C'est le principe de la soustraction d'images en astronomie et
     de son extension aux sources qui se déplacent (« Translient ») [23][24],
     transposé de la position au temps ;
   - les deux signaux passent par **un seul et même filtre blanchisseur**,
     ajusté par prédiction linéaire (ordre 8) sur les 300 ms qui précèdent
     l'attaque : ce qui sonnait déjà (une note de basse) est retiré des deux.
     Le filtre étant commun, il ne décale aucun des deux signaux par rapport à
     l'autre. C'est le préfiltrage de la corrélation croisée généralisée [7] ;
   - la même analyse est faite sur les 300 ms qui précèdent et **soustraite**
     (nouveau moins référence, comme en soustraction d'images) : il ne reste
     que ce que l'attaque a apporté.

   Vient alors la corrélation croisée entre le segment du mix (300 ms autour
   de l'attaque) et le LFE, pour tous les décalages de la plage de recherche [7]. On
   utilise sa version analytique : le maximum de son enveloppe situe le
   transitoire du LFE dans le temps, et la phase à ce maximum donne la polarité.
   Cela distingue un LFE *inversé* d'un LFE *en retard d'une demi-période*, que
   la corrélation simple confond sur un son grave. Parmi les décalages qui
   correspondent presque aussi bien que le meilleur (à 5 % près), le plus petit
   est retenu : un coup à bande étroite donne un maximum large et ondulé.
5. **Précision du décalage**, d'après la borne de Cramér-Rao de l'estimation de
   retard [8] :

   `σ_retard = √((1 − m²) / (m²·N)) / (2π·β)`

   avec `m` la ressemblance telle qu'elle est dans le segment, avec tout ce
   qui y sonne d'autre, `β` la largeur de bande
   efficace qu'ils partagent et `N = 2·B·T` le nombre d'échantillons
   indépendants du segment. Un coup à bande étroite ou noyé dans autre chose
   reçoit une grande incertitude. Cette borne est un minimum théorique : sur un
   signal très étroit ou tout en bas du spectre (sous 30 Hz, où une période
   dépasse 33 ms), l'erreur réelle peut la dépasser, et un décalage de quelques
   millisecondes n'y a de toute façon guère de sens à l'écoute. L'app n'annonce
   donc jamais une précision meilleure qu'un seizième de période du son commun
   aux deux signaux : 2 ms à 30 Hz, 0,6 ms à 100 Hz.
6. **Verdict fin**, pour les attaques présentes dans le LFE, seulement si la ressemblance des deux transitoires une fois
   réalignés dépasse le seuil (en mode « Out of phase only » : seulement si la
   corrélation sans réalignement est négative au-delà du seuil) :

   | Condition | Verdict |
   |---|---|
   | `σ_retard` > 8 ms | lié, mais décalage non mesurable |
   | `|retard|` > max(2,5 ms, 2·σ_retard) | LFE en retard / en avance de x ± σ ms |
   | aligné, phase < 60° | aligné, en phase |
   | aligné, phase > 120° | aligné, polarité inversée |
   | aligné, entre les deux | aligné, déphasé |

   2,5 ms est un quart de période à 100 Hz.

Le bandeau « Transients » affiche le verdict de la dernière attaque du mix,
avec trois degrés de lien entre les deux attaques :

- **même son, confirmé** : ressemblance d'au moins 0,7 et retard connu à 2 ms
  près : verdict fin (retard, polarité, phase) ;
- **son semblable** : ressemblance au-dessus du seuil réglé : verdict fin ;
- **seulement proche dans le temps** : le LFE a une attaque dans la plage de
  recherche mais ne ressemble pas au mix ; ce peut être un autre son tombé
  dans la fenêtre. Le retard est alors chronométré d'attaque à attaque, sans
  lecture de phase, et le verdict est affiché en couleur atténuée ;

sinon « nothing in the LFE within ±x ms ».

**Activation.** Le contrôle des transitoires est éteint par défaut (case
« Transient check on » du panneau « Transients »). Aucun détecteur n'est
parfait sur un mix complet : l'usage prévu est de mettre en solo dans le DAW
les éléments à vérifier (un kick et son envoi LFE), puis d'allumer le contrôle.

**Réglages** (panneau « Transients »). Les quatre premiers sont ceux d'un
modeleur de transitoires, en pourcentage ; la valeur réelle est affichée à côté.

| Réglage | Défaut | Effet |
|---|---|---|
| Attack | 40 % (12 ms) ; 3 ms à 100 ms | Vitesse de montée exigée : durée sur laquelle la crête est observée. Bas : seulement les coups secs. Haut : les montées lentes comptent aussi |
| Hold | 25 % (150 ms) ; 30 à 510 ms | Après un transitoire, aucun nouveau pendant ce temps |
| Release | 50 % (200 ms) ; 20 ms à 2 s | Durée pendant laquelle la queue d'un coup masque ce qui suit : rien n'est un nouveau transitoire s'il ne dépasse pas cette queue, qui décroît à cette constante de temps. Haut : une queue qui résonne n'est pas prise pour des attaques. Bas : on retrouve les coups faibles qui suivent de près un coup fort |
| Sensitivity | 70 % (6 dB) ; 100 % = 2,6 dB, 40 % = 14 dB | Montée minimale qui compte comme transitoire, pour les crêtes et pour les bandes graves ; règle aussi l'exigence « dépasser la variation habituelle du signal » |
| Search range | ±250 ms (5 à 500) | Jusqu'où le LFE est cherché avant et après l'attaque. Large : trouve un LFE très en retard. Étroit : plus précis sur une musique dense et sur les coups faibles |
| Likeness needed for a phase reading | 0,3 | Ressemblance à partir de laquelle le retard fin et la polarité sont affichés |
| Display time | 4 s | Durée d'affichage d'un verdict |

**Attribution.** Une attaque du LFE revient à l'attaque du mix la plus proche,
et une attaque du mix qui *suit* le LFE compte comme quatre fois plus loin : un
envoi arrive après sa source bien plus souvent qu'avant. Sans cela, ce qui est
détecté dans la queue d'un coup s'attribuait le LFE de ce coup et le lisait
« en avance ».

## 3. Robustesse du grave : systèmes de lecture et score

> **Ce que le score garantit, et ce qu'il ne garantit pas.** Les systèmes de
> lecture sont des modèles *électriques* : retard, polarité, filtrage, niveau.
> Un score de 100 dit que le mix résiste à ces écarts et au bass management
> courant. Il ne dit rien de l'acoustique d'une salle : sous la fréquence de
> Schroeder, les modes propres creusent la réponse de 15 à 20 dB à certaines
> places, pour la façade comme pour le caisson, quel que soit le mix.

**Question posée :** une fois sorti de l'auditorium, de combien le grave du mix
s'écarte-t-il de ce qui a été validé, selon la façon dont il est diffusé ?

### 3.1 Ce que disent les normes et la littérature

| Fait | Source | Conséquence dans l'algorithme |
|---|---|---|
| En salle, le canal sub est réglé 10 dB au-dessus d'un canal d'écran, dans sa bande | SMPTE RP 200 [9] | Le LFE est toujours compté à +10 dB |
| Le calibrage met le sub en polarité avec le centre (bruit rose sur les deux, on garde la meilleure somme) et, au besoin, retarde le LFE pour l'aligner en phase sur le centre, afin qu'un son doublé du centre dans le LFE donne une réponse lisse | SMPTE RP 200:2012 annexe A.4 [9], RP 2096-1:2017 § 7.11 [42] | La référence est ce mix aligné ; les systèmes cinéma simulent une salle qui rate ce réglage |
| Après réglage, le canal sub est plat à ±3 dB de 25 à 120 Hz, coupé raide au-dessus (au moins 24 dB/octave) | SMPTE ST 202:2010 § 6.3 [43], RP 2096-1 § 6 et 8.6 [42] | Écarts de niveau du sub essayés de ±1 à ±3 dB (dans la tolérance) et ±6 dB (au-delà) ; tolérance Soft de 3 dB ; filtres du LFE à 24 et 48 dB/octave |
| Les interactions entre le LFE et l'écran dans leur bande commune ne font l'objet d'aucune pratique normalisée ; leur effet dépend des places | Toole 2015 [44], d'après le rapport SMPTE [10] | Raison d'être de Room Sim |
| La restitution varie largement d'une salle à l'autre, et surtout entre l'auditorium et la salle ; l'écart est sévère dans le grave | Rapport SMPTE TC-25CSS 2014 [10], Hill et al. [11] | Le retard et la polarité du sub sont simulés. Le niveau du sub ne l'est pas : il varie d'une salle à l'autre, et c'est précisément pourquoi le grave ne doit pas reposer sur le LFE |
| Le LFE est optionnel à la réception, ne doit porter que de l'information d'appoint, et ne doit pas porter tout le grave du programme | UIT-R BS.775 [12] | Un LFE qui porte l'essentiel du grave est un défaut du mix |
| Les downmix deux canaux omettent le LFE | Dolby [13], UIT-R BS.775 [12] | La stéréo sans LFE est un système de lecture à part entière |
| Dans le grave, les courbes d'isosonie sont resserrées : de petits écarts de niveau s'entendent beaucoup | ISO 226:2023 [14], Leembruggen & Newell [15] | Ce qui compte est ce que l'oreille entend : le modèle de Moore (3.5 ter) ; la conversion par bande (3.2) reste pour l'affichage |
| Un écart de niveau commence à s'entendre vers 1 dB | psychoacoustique classique [16] | Repère seulement : le score n'ajoute aucun seuil (75 = 1 dB au niveau Medium) |
| Au-dessus de 40 phones, la sonie double tous les 10 phones ; en dessous, elle croît plus vite | ISO 532-1:2017 [33] | Le modèle de Moore le reproduit de lui-même ; le modèle par bande le calcule (3.2) |

### 3.2 Des dB à la sensation (ISO 226:2023)

> **Le modèle « bandes ».** Ce qui suit ne note plus le mix : c'est l'oreille de
> Moore (3.5 ter) qui juge tout (systèmes de lecture, repli, sub décalé, test
> « pas de LFE »), en direct comme dans le rapport. Le modèle par bande ne sert
> plus qu'à l'affichage (tableau par bande du rapport, tableau ISO 226 du
> panneau Dev) et au calcul si l'oreille est désactivée dans le code.

Au-dessus de 40 phones, la sonie double tous les 10 phones (ISO 532-1 [33]).
À 1 kHz cela fait 10 dB ; dans le grave, bien moins. Calcul à partir de la
formule et des paramètres d'ISO 226, autour de 80 phones :

| Fréquence | dB pour doubler (ou diviser par deux) la sensation |
|---|---|
| 25 Hz | 5,0 dB |
| 40 Hz | 5,6 dB |
| 63 Hz | 6,2 dB |
| 80 Hz | 6,6 dB |
| 100 Hz | 6,9 dB |
| 1 000 Hz | 10,0 dB |

**Un écart de 6 dB sur le grave est donc entendu comme un grave deux fois plus
fort ou deux fois plus faible.** C'est le fondement chiffré de la règle « plus
de 6 dB, c'est grave ».

**Niveau d'écoute.** La conversion n'est plus figée à 80 phones : elle suit le
niveau réel du grave et le niveau d'écoute choisi (bouton « Listening » à
gauche de Reset, toujours affiché : 60 à 100 dB(C) ; 76 à 85, en clair, sont les
niveaux des auditoriums de mixage ; 60 à 70 pour une boutique, 90 à 100 pour un
lieu très fort. Au-dessus de 90 dB(C), les courbes d'ISO 226 sont extrapolées :
la norme s'arrête à 90 phones).

1. Le niveau d'écoute est le niveau de pression qu'un canal d'écran produit
   avec le signal de calibrage à −20 dBFS RMS : 85 dB(C) en salle [9].
2. Le grave de référence de chaque bande a un niveau RMS en dBFS ; son niveau
   de pression est `niveau d'écoute + (dBFS + 20)`. Le LFE y entre avec son
   gain de lecture (+10 dB si la case est cochée).
3. ISO 226:2023 [14] donne le niveau d'isosonie `LN` (phones) d'un son pur de
   cette fréquence à cette pression, par ses formules (1) et (2) :
   `Lf = (10/αf)·lg[(4·10⁻¹⁰)^(0,3−αf)·(10^(0,03·LN) − 10^0,072) + 10^(αf·(Tf+LU)/10)] − LU`
   et l'inverse
   `LN = (100/3)·lg[(10^(αf·(Lf+LU)/10) − 10^(αf·(Tf+LU)/10)) / (4·10⁻¹⁰)^(0,3−αf) + 10^0,072]`,
   avec les paramètres `αf`, `LU`, `Tf` de sa table 1 (interpolés en fréquence
   logarithmique entre les tiers d'octave). 0,3 est l'exposant de sonie à
   1 kHz (0,25 dans l'édition 2003), 0,072 = 0,3 × 2,4 dB / 10 le seuil à
   1 kHz. Valable de 20 à 90 phones, indicative en dessous de 20 phones.
   L'édition 2023 diffère de celle de 2003 de 0,6 dB au plus ; son seuil à
   20 Hz est descendu de 78,5 à 78,1 dB, comme ISO 389-7:2019. Vérifié : au
   seuil, un son pur est à 2,4 phones à toutes les fréquences, et la formule
   (2) est bien l'inverse de la (1).
4. Doubler la sensation, c'est doubler la sonie `N` (en sones). ISO 532-1:2017
   [33] relie la sonie au niveau d'isosonie : `N = 2^((LN − 40)/10)` à partir
   de 40 phones (10 phones par doublement), `LN = 40·(N + 0,0005)^0,35` en
   dessous, où la sonie croît plus vite. Le nombre de dB par doublement est
   `Lp(LN') − Lp(LN)`, avec `LN'` le niveau d'isosonie de la sonie double,
   pris entre 10 et 80 phones (ISO 226 est indicative sous 20 phones).

Au-dessus de 40 phones, ce nombre varie peu : à 25 Hz, 5,0 dB à 60 phones ; à
100 Hz, 7,0 dB. Près du seuil il tombe : à 25 Hz, 4,4 dB à 30 phones, 3,2 dB à
20 phones, 2,0 dB à 10 phones ; à 100 Hz, 6,2 ; 4,6 ; 3,0 dB. Une sinusoïde à
25 Hz jouée à 85 dB n'est qu'à 23,5 phones : dans la bande 20–30 Hz et sur les
passages calmes, un écart compte donc près de deux fois plus que ne le dirait
la règle des 10 phones. Une version précédente appliquait cette règle partout ;
corrigée, elle fait perdre de 1 à 6 points aux fichiers de test 07, 08, 09, 10,
15 et 16, et ne change pas les autres.
Limites : la norme vaut pour des sons purs, de face, en champ libre, alors
qu'on juge ici des bandes de bruit en salle ; et la lecture en dB(C) du bruit
de calibrage est prise égale à son niveau de pression.

**Audibilité.** Un grave que personne n'entend ne compte pas ; un grave au
seuil compte pour la part des spectateurs qui l'entendent.

1. Seuil : le seuil d'audition d'ISO 226:2023 [14] (colonne `Tf` : 78,1 dB SPL
   à 20 Hz, 68,7 à 25 Hz, 51,1 à 40 Hz, 37,5 à 63 Hz, 26,5 à 100 Hz). C'est
   le seuil médian de jeunes auditeurs otologiquement normaux, en champ libre
   et binaural ; il est identique à celui d'ISO 389-7 [28], qui donne aussi le
   seuil en champ diffus (une salle), le même qu'en champ libre de 20 à 250 Hz.
2. Point par point, sur un filtre auditif : le seuil varie trop à l'intérieur
   d'une bande de notation pour une seule valeur (il baisse d'environ 22 dB
   entre 31,5 et 63 Hz, dans la seule bande 30–60 Hz). À chaque point de la
   grille d'analyse (80 points de 20 à 120 Hz), on prend le niveau du grave
   sur un filtre auditif centré sur ce point (ERB de Glasberg & Moore [29] :
   24,7·(4,37·f/1000 + 1), soit 27 Hz à 25 Hz, 29 Hz à 40 Hz, 32 Hz à 70 Hz,
   36 Hz à 100 Hz : l'oreille intègre l'énergie sur cette largeur), qu'on
   compare au seuil du son pur à **sa** fréquence. L'audibilité d'une bande est
   la part de sa puissance au-dessus du seuil. Un système de lecture ou une
   place de salle qui monte ou baisse la bande décale ce profil d'autant.
   Vérifié : deux sons purs de même niveau dans la bande 30–60 Hz sont
   entendus par 4 % des auditeurs à 33 Hz et par 86 % à 57 Hz.
3. Dispersion entre auditeurs : les seuils individuels se répartissent autour
   de la valeur de la norme ; ISO 28961 [27] en donne les centiles, et la
   littérature sur les basses fréquences cite un écart-type de l'ordre de
   5 dB [25][30]. La part d'auditeurs qui entendent une bande de niveau `L`
   est `Φ((L − Tf) / 5 dB)`, Φ étant la loi normale : 50 % au seuil, 98 % à
   10 dB au-dessus, 2 % à 10 dB en dessous.
4. Dans le score : chaque bande pèse selon le grave **entendu** (sa puissance
   × la part qui l'entend), et la note d'un système est multipliée par la part
   d'auditeurs qui entendent le grave tout court (celle de sa bande la plus
   audible). Une bande inaudible rendue audible par un boost compte aussi. La
   dépendance au niveau du sub ne retient que les écarts entendus.

Conséquence : le même mix, joué plus bas, ou écouté à un niveau de calibrage
plus faible, perd les problèmes devenus inaudibles. Mesuré, avec l'oreille de
Moore : un LFE identique à la façade vaut 0 à −20 dBFS et 100 à −86 dBFS
(inaudible à 85 dB(C)) ; à −54 dBFS, 0 à 85 dB(C) et 100 à 70 dB(C). La croissance très rapide de la
sonie juste au-dessus du seuil dans le grave [25] justifie qu'une bande
nettement au-dessus du seuil compte entièrement.

Limites : le masquage par le reste du mix n'est pas modélisé, seul le seuil
absolu l'est ; et le seuil vaut pour de jeunes auditeurs, il est plus haut chez
la plupart des adultes. L'audibilité se désactive dans le code
(`tuning.audibility`) si besoin.

### 3.3 Référence

Le mix tel qu'il est entendu en auditorium calibré : canaux d'écran, plus LFE à
+10 dB, sub à l'heure et en polarité. Tout est mesuré par rapport à elle.

### 3.4 Systèmes simulés

Chaque système est une paire de filtres, l'un appliqué à F (L+C+R), l'autre au
LFE, avant leur somme. La puissance de la somme se déduit des spectres et
inter-spectres déjà mesurés, sans refiltrer l'audio :

`P = |Gf|²·Sff + |Gl|²·Sll + 2·Re(Gf·conj(Gl)·Sfl)`

Le terme croisé est pris tel qu'il est mesuré, coïncidences de hasard
comprises : deux sons sans rapport qui partagent les mêmes fréquences graves
interfèrent bel et bien sur la durée de la moyenne, et chaque système change
cette interférence. Elle est donc signalée, comme la donne le domaine
temporel (vérifié à 0,1 dB près, § Ce qui est vérifié). Une version
précédente effaçait la cohérence sous 2σ à 3σ du hasard : elle sous-estimait
de 0,5 dB les interactions faibles et a été retirée.

Ces spectres sont lissés sur la grille avec des noyaux étroits, aussi fins
que la fenêtre d'une seconde le permet (2 Hz, ou 1,5 fois l'écart entre deux
points de la grille) : un son pur garde son niveau jusqu'aux bords de la bande
20–120 Hz (à 0,16 dB près de 21 à 118 Hz). Le lissage en tiers d'octave reste
celui de l'affichage et de la Phase Alert.

| Famille | Cas | Nombre |
|---|---|---|
| Cinéma | sub trop près ou trop loin de 0,9 m et 1,7 m (soit ±2,5 et ±5 ms à 343 m/s), ou en place × polarité normale ou inversée | 10 |
| Bass management | canaux d'écran croisés vers le sub (Linkwitz-Riley 4ᵉ ordre) à 60, 80, 100 Hz, LFE passe-bas 120 Hz ; avec et sans passe-bas raide à 120 Hz tenant lieu de filtre d'encodeur. Le grave d'écran redirigé vers le sub garde son niveau (gain 1, recombiné en passe-tout) ; seul le canal LFE reçoit le +10 dB, comme le distingue la SMPTE RP 200 [9] | 6 |
| Stéréo | le mix sans son LFE, comme dans tout downmix deux canaux. Seul le LFE est retiré : la façade reste sommée comme dans la référence, pour que la façon dont L, C et R se replient (qui ne dépend pas du LFE) ne compte pas comme une perte | 1 |

**Dépendance au niveau du sub (« LFE level dependence »).** Chacun des 16
systèmes cinéma et bass management est recalculé avec son sub réglé à ±1, ±2
et ±3 dB : la tolérance du canal sub d'un cinéma étalonné (ST 202 § 6.3,
RP 2096-1 § 8.6 [42][43]). Au-delà, la salle n'est plus conforme et n'est pas
simulée. Avec un LFE sans rapport avec la façade, le grave suit simplement la
somme des puissances : c'est attendu, tout comme un grave qui monte de 1 dB
quand il est entièrement dans un LFE joué 1 dB plus fort. Ce qui compte est
l'écart à cette attente, tel que l'oreille l'entend (Moore, 3.5 ter) :

`R = [N(système, sub décalé) / N(système)] / [N(LFE sans rapport, sub décalé) / N(LFE sans rapport)]`

`N` est la sonie long terme du grave. Le « LFE sans rapport » est le même
système sans le terme croisé écran / LFE.

Chaque cas est noté comme un système de lecture (3.5 ter) : `R` en
doublements de sonie, contre la tolérance ST 202 telle que l'oreille l'entend
(100 sans écart, 50 à la tolérance, 0 un doublement au-delà), lu aussi avec
l'incertitude élargie (6 ter). La dépendance au niveau est le pire cas (comme
l'interaction), et entre au score avec un poids de 1 : un sub dans sa
tolérance est un système de lecture conforme comme un autre. Sur le spectre,
la ligne « LFE off level » donne l'écart entendu qui fait ce score, en dB de
l'échelle de tolérance.

Calcul : pour chaque système, les filtres de l'oreille sont formés une fois
sur le système tel qu'il joue, puis chaque niveau de sub est lu à travers eux
(l'excitation est alors une somme pondérée des intensités : vérifié identique
à l'excitation directe à 0,001 dB près). C'est la même approximation que pour
les décalages de tolérance et d'incertitude : la pente basse des filtres, qui
dépend du niveau, n'est pas recalculée pour 1 à 3 dB. Coût : l'analyse de
fichiers tourne environ 9 fois plus vite que le temps réel. (Une version
précédente notait ce juge bande par bande, avec ISO 226 : retirée.)

La valeur affichée est la **moyenne** de l'écart entendu sur tous les cas
calculés (16 systèmes × 6 niveaux), avec le **maximum** entre parenthèses.

Un écart négatif est une annulation qui s'installe, un écart positif un grave
qui sort d'une annulation. Les niveaux négatifs sont gardés : avec un LFE plus
fort que la façade et en opposition, *baisser* le sub rapproche les deux de
l'annulation.

### 3.4 bis Seulement L, C, R et le LFE

Le score et le verdict sont ceux d'une lecture **3.1** (L, C, R, LFE). Seules
ces quatre voies sont analysées. Les surrounds, arrières, larges et
hauteurs ne le sont pas : en pratique ils n'ont rien sous 60 à 80 Hz, et le
grave d'un mix cinéma est dans L, C, R et le LFE. Une version précédente les
sommait en une voie S ; elle a été retirée, car un grave corrélé de S faisait
bouger le score en bass management alors que le mix ne posait aucun problème
(par exemple un upmix compatible avec le repli). Les fichiers de surrounds
restent lus pour les contrôles du livrable (§ 6 bis).

**Le bandeau des enceintes.** Deux groupes : LR et CENTER. L et R sont liés :
un clic les met en solo ensemble, un Option-clic les coupe ensemble (dans
l'analyse). La lampe de LR est la plus forte des lampes de L et de R. Sur une attaque fautive du LFE,
seules les enceintes qui portent l'attaque (à moins de 20 dB de la plus
forte) s'allument.

**Sous le score, sur le spectre.** Deux lignes :

- « Playback chain : X dB » : le pire écart que l'oreille entend sur un
  système de lecture, repli sans LFE compris (en dB de l'échelle de
  tolérance) ; en blanc dans la moitié de la tolérance, en orange jusqu'à
  elle (score sous 75), en rouge au-delà (score sous 50) ;
- « LFE off level : X dB » : l'écart qui fait le score du juge « sub décalé de
  1 à 3 dB » (3.4), mêmes couleurs.

**La carte « Playback chains ».** Dans chaque case, l'écart que l'oreille
entend sur ce système (celui qui est noté), et dessous, pour information, la
bande qui baisse le plus et celle qui monte le plus. La couleur est celle du
score du système. Sous le tableau, les mêmes lignes que le rapport : le score
(le plus bas des trois juges), puis chaque juge avec son score et ce qu'il lit
(pire système et grave entendu ; repli et grave entendu, niveau et part du
LFE ; sub décalé et écart), et le modèle de sonie (Moore). Aucune de ces
valeurs n'est lissée : ce sont celles du rapport. Les scores des fichiers de
test sont dans `FICHIERS_TEST.md`.

### 3.5 Note d'un système

**Par défaut, c'est l'oreille de Moore qui note (3.5 ter).** Ce qui suit, la
note bande par bande en dB, reste le modèle « bandes » : il sert à l'affichage
(écarts par bande, rapport) et au calcul si l'oreille est désactivée.

Pour chaque système et chaque bande (20–30, 30–60, 60–90, 90–120 Hz) :

1. `écart = niveau du système − niveau de la référence`, en dB, borné à ±24 dB.
2. **Score de bande**, sur une échelle qui traduit la norme : `T` la tolérance
   du niveau choisi (ST 202 ; Medium : 2 dB, voir 3.6), `D` le nombre de dB qui
   double la sonie dans cette bande, calculé par ISO 226 au niveau réel de la
   bande au niveau d'écoute choisi (voir 3.2 ; vers 80 phones il vaut environ
   5,0 ; 5,6 ; 6,4 ; 7,0 dans les quatre bandes, moins près du seuil).

   | Écart | Score |
   |---|---|
   | 0 dB | 100 |
   | dans la tolérance | `100 − 50 × |écart| / T` (Medium : 1 dB = 75) |
   | à la tolérance | 50 : la limite de la ST 202 |
   | au-delà | `50 × (1 − (|écart| − T) / D)` : 0 un doublement de sonie au-delà |

   Dans la tolérance, compter en dB ou en doublements de sonie donne la même
   chose (le rapport écart / tolérance est le même) ; au-delà, la sonie décide
   de la vitesse : près du seuil, où quelques dB doublent déjà la sonie, le
   score tombe plus vite. Aucun chiffre ajouté : 50 est la tolérance, 0 un
   doublement de sonie (ISO 226, ISO 532-1), le reste est leur interpolation.
3. Une bande compte quand l'auditeur médian l'entend, dans le mix ou sur le
   système (ISO 226, ISO 28961). **Score du système = la bande la plus basse**
   (la ST 202 demande chaque bande dans la tolérance) : une annulation à 40 Hz
   n'est jamais masquée par du niveau à 100 Hz.

### 3.5 bis Au choix : la sonie de Zwicker (ISO 532-1)

Dans le code seulement (`tuning.zwicker`, l'oreille de Moore désactivée) : la
case de l'app a été retirée, l'oreille de Moore est le seul modèle du direct et
du rapport. Activée, les systèmes cinéma, bass management et other systems, et chaque place
de Room Sim, ne sont plus notés bande par bande : **tout le grave est noté par sa sonie**, calculée par la
méthode de Zwicker pour les sons stationnaires d'ISO 532-1:2017 [33].

1. Le grave de la référence et celui du système sont rangés en tiers d'octave
   de 25 à 125 Hz (niveaux en dB SPL au niveau d'écoute choisi, comme en 3.2).
   Les tiers d'octave plus hauts sont laissés vides : seul le grave est jugé.
2. Sonie `N` en sones, champ **diffus** (une salle de cinéma dans le grave ;
   la TASA [46] additionne d'ailleurs les canaux en puissance, comme le champ
   réverbéré d'une salle). Code porté de l'annexe A.4 de la norme (programme
   normatif, publié gratuitement par l'ISO) ; vérifié sur son annexe B.2 :
   83,2957 sone et 103,80 phones pour le signal de test 1, sonie spécifique
   identique à 0,0001 près.
3. `doublements = log2(N système / N référence)`. La tolérance `T` reste en
   dB : on calcule la sonie de la référence montée et baissée de `T` dB, ce qui
   donne la marge en doublements `t`, à la hausse et à la baisse.
   `pénalité = borne(|doublements| − t, 0, 1)` : zéro dans la tolérance, 1 un
   doublement (ou une division par deux) au-delà. Même règle que la note par
   bande, sans plafond sur `t`.

Ce qui change : sous 90 Hz, le modèle de Zwicker range tous les tiers
d'octave de 25 à 80 Hz dans **une seule bande critique**. Une annulation à
40 Hz compensée par du niveau à 70 Hz y est en partie masquée, alors que la
notation par bande la compte entière. Le modèle est donc plus indulgent sur
les annulations étroites, et plus juste sur ce que l'oreille additionne.
Mesuré sur les fichiers de test, score moyen sur le fichier (case LFE +10 dB
cochée / décochée), par bande puis Zwicker : inchangés pour les cas extrêmes
(01 : 100 ; 05 : 7 et 6 ; 17 : 21 et 21) ; plus hauts pour les annulations
partielles (19 : 3 → 27 et 43 → 84 ; 20 : 8 → 36 et 61 → 91 ; 12 : 0 → 23 et
40 → 69).

**Room Sim aussi.** À chaque place, le grave entendu est comparé, en sonie, au
grave que les mêmes enceintes donneraient à cette place avec l'interférence du
mix validé : c'est la même question que la note par bande (ce que le mix
ajoute à la salle), posée sur la sonie de tout le grave. La tolérance devient
de même une marge en doublements, calculée place par place. Mesuré, moyenne
des quinze salles : LFE sans rapport, 10 dB sous l'écran, 100 dans les deux
modèles ; le même LFE copié sur l'écran, 82 bande par bande et 55 avec
Zwicker (à une place, les annulations de plusieurs bandes s'additionnent dans
la même sonie au lieu d'être pesées chacune par sa part). Coût : 5 ms par
mise à jour des quinze salles.

Ce que le modèle ne change pas : la dépendance au LFE (le repli stéréo garde
sa notation par bande, car son poids de l'infra-grave est défini par bande)
et la dépendance au niveau du sub. Coût dans Playback Sim : un calcul de sonie
par système, soit une vingtaine par analyse.
Limite : ISO 532-1 garde les corrections d'isosonie d'ISO 226:1987 (la norme
le dit, pour la continuité), pas celles de 2023.

### 3.5 ter L'oreille : le modèle de Moore (ISO 532-3), par défaut

SubGUARD écoute le mix comme une oreille, dans des salles virtuelles parfaites :
ce qu'un auditeur entendrait différemment de ce que le mix veut dire. Ce qui ne
s'entend pas (noyé, trop bref, sous le seuil) ne compte pas ; ce qui s'entend
compte, même bref. L'oreille est le modèle de sonie des sons variables de Moore,
Glasberg, Varathanathan et Schlittenlacher [56], celui de l'ISO 532-3:2023
(`core/MooreLoudness`).

| Étape | Ce que fait l'oreille | Source |
|---|---|---|
| Oreille externe et moyenne | gain du champ sonore à la cochlée (champ diffus ; −34 dB à 20 Hz, −18 dB à 50 Hz, −12 dB à 100 Hz) | filtres du code des auteurs [58] |
| Filtres auditifs | un tous les 0,25 Cam à partir de 1,75 Cam (48 Hz) : **aucun filtre centré sous 48 Hz** ; pentes arrondies, la pente basse s'élargit avec le niveau | [56], constantes [58] |
| Excitation → sonie spécifique | compressive, avec le seuil d'excitation de chaque filtre ; un son de 1 kHz à 40 dB SPL vaut 1 sone | [56], constantes [58] |
| Deux oreilles | inhibition binaurale : un son diotique est 1,5 fois plus fort que d'une seule oreille | [56] |
| Une note | sonie court terme, par filtre : montée 22 ms, descente 30 ms | [57] via [58] |
| Une phrase | sonie long terme : **montée 99 ms, descente 751 ms** (la version de 2016 avait 2 s) | [57] via [58] |
| Seuil d'audition (absolu et masqué) | une sonie de 0,003 sone, environ 2 phones | Moore 2014 [59] |
| Masquage | par les filtres eux-mêmes : un son proche et plus fort occupe les mêmes filtres (sonie partielle disponible, Ward [60], hors verdict) | [56] |

**Systèmes cinéma et bass management.** À chaque lecture, la sonie long terme
du grave entendue sur le système est comparée à celle du mix de référence. La
tolérance ST 202 est traduite par le modèle lui-même : la sonie de la référence
déplacée de ±2 dB (Medium) donne la tolérance en doublements de sonie, vers le
haut et vers le bas. Score : 100 sans écart, 50 à la tolérance, 0 un doublement
de sonie au-delà (même échelle que 3.6). Une note qui sort plus fort s'entend
tout de suite (montée 99 ms) ; un creux bref ne baisse presque pas la sonie
perçue (descente 751 ms) : il se noie.

**Repli stéréo sans LFE.** Jugé comme les systèmes (choix de l'utilisateur) :
la sonie long terme du grave entendue sans le LFE contre celle du mix de
référence, avec la tolérance ST 202 traduite par le modèle. La norme est écrite
pour la salle ; l'appliquer au repli est une hypothèse, marquée comme telle. Ce
que l'oreille n'entend presque pas (un grave très bas que le LFE porte seul,
masqué par le grave de l'écran et atténué par l'oreille moyenne) pèse peu dans
la sonie : le repli ne le compte que pour ce qu'il change à ce qu'on entend.

| Hypothèse | Pourquoi |
|---|---|
| La tolérance ST 202 juge aussi le repli | choix de l'utilisateur (« est-ce qu'on perd trop de grave au repli ») ; la norme vise la réponse d'une salle |
| Lectures : la fenêtre d'analyse (1 s de Hann, environ 0,4 s équivalente) | plus lente que l'oreille (64 ms sous 80 Hz pour Moore) : un événement plus court que la fenêtre est lu dilué |

La sonie partielle (Moore, Glasberg et Baer 1997, via Ward [60]) reste dans le
code (`MooreLoudness::partialLoudness`), vérifiée par les tests, sans servir au
verdict.

**Mesuré.** Contre ISO 226:2023, des sons purs au seuil se lisent à 2 phones
± 2 (31,5 à 125 Hz) ; le contour de 40 phones se lit de 43,8 à 45,8 phones dans
le grave : le modèle, tel que codé par ses auteurs, entend le grave moyen 4 à 6
phones plus fort que l'ISO 226. Comme les systèmes sont jugés par rapport à la
référence, ce biais commun pèse peu ; il est donné tel quel.

**Ce qui n'a pas été lu.** Le texte de l'ISO 532-3 (seul l'aperçu), l'article de
1997 et celui de 2018. Les constantes viennent du code MATLAB des auteurs, par
sa traduction Python vérifiée contre lui [58] ; les équations de sonie partielle
de la thèse de Ward [60], qui les reproduit et en approche k par un polynôme.

**Pourquoi Moore : comparaison dans le grave.** Trois modèles normalisés ont été
passés sur des sons purs de 20 à 125 Hz : pour chacun, le niveau qui sonne aussi
fort qu'un 1 kHz à 20, 40, 60 et 80 phones, comparé aux contours mesurés d'ISO
226:2023 [14] (outil de comparaison hors de l'app ; ECMA-418-2 codé depuis le
texte de la norme [61], sonie de base de sa clause 5, que la norme dit presque
égale à sa sonie complète pour des sons purs ; calibrage vérifié : 1 kHz à
40 dB, 0,97 sone_HMS).

| Modèle | Écart à ISO 226:2023, 20–125 Hz, 20–80 phones | Pire écart | Filtres dans 20–120 Hz |
|---|---|---|---|
| Moore et al., ISO 532-3 (l'oreille de SubGUARD) | 3,4 dB RMS | 6,1 dB (50 Hz, 20 phones) | un tous les 0,25 Cam, environ 30 Hz de large, le plus bas à 48 Hz |
| ECMA-418-2, modèle de Sottek | 7,9 dB RMS | 21 dB (20 Hz, 20 phones) | deux : 41 et 82 Hz, 82 Hz de large |
| Zwicker, ISO 532-1 | 11,4 dB RMS | 14 dB | une bande critique pour 25–80 Hz |

ECMA-418-2 est ajusté sur ISO 226:2003 mais, sous 40 Hz et à bas niveau, il
entend le grave beaucoup plus fort que la norme (13 à 21 dB de trop à 20–31,5 Hz
à 20 phones) ; ses filtres, calés sur l'échelle de Zwicker, sont trop larges
pour séparer une annulation à 40 Hz du niveau à 70 Hz. Moore reste le plus
proche des contours mesurés dans tout le grave et le plus fin en fréquence :
il est gardé. Sa faiblesse connue reste le 20–30 Hz, entendu par le flanc du
filtre de 48 Hz.

### 3.6 Score

Le pire cas de trois juges :

`robustesse = min (score du pire système cinéma ou bass management, score du repli sans LFE, score du pire sub décalé de 1 à 3 dB)`

**Refusé sous 50** : hors de la tolérance ST 202, telle que l'oreille
l'entend, sur un système de lecture ou au repli sans LFE. **Orange sous 75** :
dans les normes, pas parfait (plus de la moitié de la tolérance).

**Interaction** : la plus forte valeur de `pertinence × pénalité` parmi les
systèmes cinéma et bass management. C'est le pire cas, pas une moyenne : un mix
qui s'annule sur un système plausible n'est pas rendu sûr par les systèmes où
il survit. Chaque système qu'un cinéma conforme admet compte pleinement : les
normes disent ce qui est permis, pas combien de salles le font, et aucune
enquête publiée ne permet de pondérer. Le score est donc celui du pire cas
conforme, comme une tolérance.

| Système | Pertinence | Appui |
|---|---|---|
| Cinéma, sub à 0 ms (les deux polarités) | 1 | RP 200 A.4, RP 2096-1 7.11 [9][42] |
| Cinéma, sub en retard ou en avance (±2,5 et ±5 ms) | 1 | T/4 et T/2 à 100 Hz, Mouterde et coll. [45] |
| Bass management (les six cas) | 1 | |

**Repli sans LFE : la tolérance ST 202 (hypothèse).** Les downmix deux canaux
omettent le LFE [12][13]. Aucune norme ne donne de tolérance en dB pour le
grave perdu au repli ; ce qui est publié :

- « Elements of the mix that can be heard by the listener in 5.1 channel
  surround should also be detectable to the listener in a 2.0 downmix »
  (Free TV Australia OP-60, § 4 [51]), et les downmix ne contiennent pas le LFE
  (§ 14) ;
- le LFE s'emploie avec les voies principales : « sending any critical
  information not just to the LFE channel, since all consumers may not hear
  it » (Dolby, réponse publiée par TV Technology [52]).

Le repli est jugé comme un système de lecture : la sonie long terme du grave
entendue sans le LFE contre celle du mix, avec la tolérance ST 202 traduite
par l'oreille (3.5 ter). C'est un **choix de l'utilisateur, marqué
hypothèse** : la ST 202 est écrite pour la réponse d'une salle, pas pour un
downmix. Plus sévère que la détectabilité d'OP-60 (une version précédente :
seule une bande entendue qui devenait inaudible comptait), il compte toute
perte de grave entendue au-delà de la tolérance. Ce que l'oreille n'entend
presque pas (une infra très basse portée par le seul LFE) pèse peu dans la
sonie, sans traitement à part. (Une version encore antérieure pondérait
l'infra par le coupe-bas de la RP 2096-1 : retirée.)

**Pas de cinéma avec coupe-bas parmi les systèmes.** La RP 2096-1 permet à
une salle de couper son sub sous 25 Hz, mais ce qu'une salle coupe ne dépend pas
du mix et aucun mix ne peut l'empêcher : ce cas n'est pas simulé.

Mesuré par les tests (niveau Strong, écoute à 85 dB(C)) :

| Grave dans le LFE | Score du repli | Robustesse |
|---|---|---|
| Sinusoïde seule à −20 dBFS, de 20 à 100 Hz | 0 | 0 |
| Sinusoïde seule à 20 Hz, −60 dBFS (sous le seuil) | 100 (rien d'entendu) | — |
| Bruit large bande 20–120 Hz, seul | 0 | 0 |
| LFE sans rapport, 6 dB au-dessus de l'écran | — | 4 (le repli perd plus que la tolérance) |

Les chaînes lisent ce qui joue sur la fenêtre d'analyse en cours (0,1 s), et
la relation de phase entre l'écran et le LFE sur une moyenne exponentielle de
1,5 s, qui a la variance d'une fenêtre rectangulaire de 3 s : le court terme
d'EBU Tech 3341. L'oreille de Moore suit ensuite dans le temps (3.5 ter).
Comparé à une référence temporelle (§ Ce qui est vérifié) : 0,12 dB d'écart
moyen au plus de 30 à 120 Hz, 0,56 dB de 20 à 30 Hz. Le chiffre affiché est
la valeur calculée, arrondie, sans lissage ni hystérésis.

**Niveau de sévérité.** Le sélecteur au-dessus du spectre règle à la fois le
seuil de l'alerte de phase et la tolérance `T` du score. Les trois tolérances
viennent de la SMPTE ST 202 [43] :

| Niveau | Alerte de phase à partir de | Tolérance du score | Appui |
|---|---|---|---|
| Soft | corrélation 0,90 | 3 dB | tolérance en tiers d'octave d'un cinéma étalonné, 25–120 Hz (ST 202 § 6.3, RP 2096-1 § 8.6) |
| Medium | 0,75 | 2 dB | la même en bandes d'octave (« réduire la tolérance de 1 dB », note du § 6.3) |
| Strong | 0,50 | 1 dB | appariement de niveau des voies écran entre elles (ST 202 A.8) |

**Medium est la référence absolue** : niveau par défaut de l'app et de
l'analyse de fichiers, niveau du verdict et des vecteurs de conformité. Sa
tolérance de 2 dB est celle que la ST 202 donne pour une mesure en bandes
d'octave ; nos quatre bandes (10 à 30 Hz de large) sont de cet ordre. Soft
et Strong restent disponibles pour l'étude ; un niveau enregistré par une
version antérieure n'est pas repris.

Les repères ne dépendent pas du niveau de sévérité : LFE identique à la façade
0, LFE seul vers 3 à 5.

### 3.7 Lecture du score et valeurs de référence

| Score | Sens |
|---|---|
| 100 | Aucun écart entendu, sur aucun système ni au repli sans LFE |
| 75 | 1 dB d'écart entendu au niveau Medium : la moitié de la tolérance (dessous : orange) |
| 50 | La tolérance de la ST 202, sur un système ou au repli (dessous : refusé) |
| 0 | Un doublement de sonie au-delà de la tolérance |

Mesurées par les tests, sur bruit blanc à −20 dBFS, au niveau Strong (1 dB),
écoute à 85 dB(C), avec l'oreille de Moore :

| Mix | Robustesse |
|---|---|
| Façade seule, LFE muet | 100 |
| LFE sans rapport avec la façade, 10 dB sous elle à l'écoute | 79 (interférence de hasard) |
| LFE 10 dB sous la façade, à 30 % copié sur elle | 48 |
| LFE 10 dB sous la façade, à 60 % copié sur elle | 36 |
| LFE sans rapport, aussi fort que la façade | 30 |
| LFE aussi fort que la façade, à 30 % copié sur elle | 32 |
| LFE aussi fort que la façade, à 60 % copié sur elle | 20 |
| LFE 10 dB sous la façade, entièrement copié sur elle | 16 |
| LFE sans rapport, 6 dB au-dessus de la façade | 4 |
| LFE seul | 0 |
| LFE identique à la façade | 0 |
| LFE identique mais en retard de 5 ms | 0 |

Le même mix (LFE 10 dB sous la façade, à 60 % copié) : Soft 49, Medium 42,
Strong 36.

Même 10 dB sous la façade, un LFE entièrement copié sur elle fait varier le
grave de près de 6 dB entre un sub en polarité et un sub inversé. Ce bruit de
test est faible dans le grave : près du seuil, l'oreille rend chaque écart plus
audible, d'où des scores bas. Sur un grave de cinéma plus fort, les mêmes mix
remontent.

### 3.8 Ce qui est établi et ce qui est supposé

| Élément | Statut |
|---|---|
| LFE à +10 dB, omission du LFE en downmix, rôle d'appoint du LFE | Normes [9][12][13] |
| L'oreille qui juge (systèmes et repli) | Modèle de sonie de Moore et al., ISO 532-3 [56][57] ; constantes du code des auteurs [58] ; seuil 0,003 sone [59] (3.5 ter) |
| Conversion dB → sensation par bande (affichage seulement) | Calculé depuis ISO 226:2023 [14] et ISO 532-1:2017 [33] (relation sone / phone) |
| Seuil d'audition par bande (affichage seulement) | ISO 226:2023 [14] / ISO 389-7:2019 [28], point par point sur la grille, niveau pris sur un filtre auditif [29] |
| Dispersion des seuils (écart-type 5 dB) | Ordre de grandeur publié [25][30] ; les niveaux d'isosonie mesurés qui fondent ISO 226:2023 ont eux-mêmes un écart-type d'environ 5 à 6 dB [32]. ISO 28961 [27] donne la distribution exacte des seuils, fréquence par fréquence : non consultée (payante), la valeur uniforme de 5 dB reste une approximation |
| Tolérances des trois niveaux (3 ; 2 ; 1 dB) | ST 202 [43] : ±3 dB en tiers d'octave (§ 6.3, aussi RP 2096-1 § 8.6 [42]) ; ±2 dB en octaves (note du § 6.3) ; 1 dB d'appariement des voies écran (A.8) |
| Filtres de bass management (Linkwitz-Riley 24 dB/oct) | Pente : au moins 24 dB/octave au-dessus de 120 Hz pour le LFE [42]. Le filtre exact varie selon les appareils |
| Filtre d'encodeur (Butterworth 8ᵉ ordre à 120 Hz) | Coupure « extrêmement raide » à 120 Hz [43] ; le filtre LFE de Dolby Digital Plus n'est pas public |
| Écarts de niveau du sub (±1, ±2, ±3 dB) | Tolérance du canal sub [42][43] ; au-delà, la salle n'est plus conforme et n'est pas simulée |
| Étendue des défauts de salle (±5 ms, polarité) | Le calibrage vise un sub en polarité et en phase avec le centre [9][42] ; ni ST 202 ni RP 2096-1 ne donnent de tolérance de délai. Mouterde et coll. 2024 [45] (écoute de 23 experts, façade et subs L-Acoustics) : un décalage de T/6 (T : période à la coupure) reste jugé bon, la qualité est au plus bas vers T/2 ; la perte spectrale ne dépend presque pas du sens. À 100 Hz (T = 10 ms), ±2,5 ms vaut T/4 et ±5 ms T/2 : l'étendue simulée va jusqu'au pire cas de l'étude, dans les deux sens |
| Coupe-bas du sub sous 25 Hz | RP 2096-1 [42] (optionnel, 12 dB/octave) : pas simulé, ce qu'une salle coupe ne dépend pas du mix |
| Tolérance ST 202 appliquée au repli sans LFE | **Hypothèse** (choix de l'utilisateur) : la norme vise la réponse d'une salle ; aucune norme ne chiffre le grave perdu au repli (3.6) |
| Pertinences des systèmes (toutes à 1), dépendance sans facteur (1,00), poids de la dépendance au niveau (1) | Règle de tolérance : tout ce qu'une norme admet compte pleinement, le score garde le pire. Aucune pondération par la fréquence des défauts, faute de statistique publiée |
| Acoustique de la salle (modes, places) | Hors des systèmes électriques et **hors du score** ; montrée à part par Room Sim (modèle modal) |
| Voies prises en compte | L, C, R et LFE seulement (3.1) ; les autres voies n'ont pas de grave utile en pratique (3.4 bis) |
| ISO 226 pour des bandes de bruit et de la musique | **Approximation**, qui ne sert plus au jugement des systèmes : ISO 226 décrit des sons purs continus ; l'oreille de Moore, conçue pour les sons complexes et variables, juge (3.5 ter) |
| Le score sur 100 | **Indice propre à SubGUARD**, construit à partir de normes et de mesures publiées, sans pondération choisie ; ce n'est pas une mesure normalisée de la qualité d'un mix. Le verdict qui en découle est bâti comme ceux des normes de sonie (6 ter) |

### 3.8 ter Réglages Dev : sourcé ou hypothèse

Chaque réglage de l'onglet Dev porte une étiquette : **sourcé** (vert) quand
sa valeur par défaut vient d'une publication, **hypothèse** (orange) quand
c'est un choix. Survoler l'étiquette donne la raison. Les réglages restent
modifiables dans Dev ; leurs valeurs par défaut sont sourcées, sauf le plafond
de dépendance, qui porte l'hypothèse du repli jugé par la ST 202. Les
valeurs enregistrées par une version antérieure (réglages de version 1) sont
ignorées au démarrage, pour ne pas ramener les anciennes hypothèses.

| Réglage | Défaut | Statut | Appui |
|---|---|---|---|
| Tolérance Soft | 3 dB | **sourcé** | tolérance en tiers d'octave d'un cinéma étalonné de 25 à 120 Hz (ST 202 § 6.3, RP 2096-1 § 8.6) [42][43] |
| Tolérance Medium | 2 dB | **sourcé** | la même en bandes d'octave, moins 1 dB (ST 202, note du § 6.3) [43] |
| Tolérance Strong | 1 dB | **sourcé** | appariement de niveau des voies écran (ST 202 A.8) [43] |
| Poids en retard, en avance | 1 ; 1 | **sourcé** | tout placement admis compte pleinement ; T/4 et T/2 à 100 Hz, T/2 jugé le pire, peu d'effet du sens [45] ; le calibrage aligne le sub sur le centre [9][42] sans dire combien de salles le ratent |
| Plafond de dépendance au LFE | 1,00 | **hypothèse** | le repli sans LFE est jugé par la tolérance ST 202 comme un système, sans facteur ajouté (1) : choix de l'utilisateur, la norme vise la salle ; le LFE ne doit pas porter le grave du programme (BS.775 [12], Dolby [52]) |
| Dépendance au niveau : poids | 1 | **sourcé** | un sub à ±1–3 dB reste dans la tolérance du canal sub [42][43] : un système conforme comme un autre |
| Pires places : poids, part (Room Sim) | 0 ; 10 % | **sourcé** | une salle se juge sur la moyenne spatiale de sa zone d'écoute (ST 202 A.3.5) [43] ; Room Sim est hors du score |
| Creux contre pics : marge (Room Sim) | 0 | **sourcé** | la tolérance ST 202 est symétrique (±3 dB) : un creux compte comme un pic. Un creux n'est détecté qu'à une taille plus grande [35], mesuré au-dessus de 63 Hz seulement |

Lues depuis : SMPTE RP 200:2012 [9], ST 202:2010 [43], RP 2096-1:2017 [42],
Toole 2015 [44], Mouterde et coll. 2024 [45], le standard TASA [46] et ISO
532-1:2017 [33] (son programme normatif, téléchargé chez l'ISO). Elles sourcent
les trois tolérances, les écarts de niveau du sub, les pentes de filtre, le
coupe-bas sous 25 Hz, la symétrie avance / retard et le modèle de Zwicker ;
aucune ne donne de tolérance de délai. Sans effet sur le score : RP 2054:2010
(un extrait sans la méthode) et Kaltheuner et coll. 2024 (réseaux audio AVB).
Toujours manquant : S. E. Olive, P. L. Schuck, J. G. Ryan, S. L. Sally,
M. E. Bonneville, « The Detection Thresholds of Resonances at Low
Frequencies », *JAES* 45(3), 116–128 (1997), pour la marge creux / pics.

### 3.8 bis Dépendance au LFE : ce que dit la littérature

| Source | Ce qu'elle établit |
|---|---|
| UIT-R BS.775 [12] | Le LFE est optionnel à la réception et ne doit porter que de l'information d'appoint, pas tout le grave du programme |
| AES TD1009 [17] | Le LFE est en général omis des downmix automatiques ; éviter d'y placer seul un contenu essentiel |
| ATSC A/52 (AC-3, E-AC-3) [18], Dolby [13] | Le downmix deux canaux réunit tous les canaux sauf le LFE |
| EBU Tech 3343 / UIT-R BS.1770 [19] | Le LFE est exclu de la mesure de sonie : un grave placé dans le LFE échappe au contrôle de loudness |
| Netflix, spécifications de mixage [20] | Un stéréo fabriqué à la main peut inclure le LFE, replié entre −8 et −12 dB et filtré à 200 Hz ou moins |
| Free TV Australia OP-60 [51] | Ce qui s'entend en 5.1 doit rester détectable dans le downmix 2.0 (hors éléments du seul LFE) ; les downmix ne contiennent pas le LFE |
| Dolby, via TV Technology [52] | Ne pas envoyer d'information importante au seul LFE : tous les auditeurs ne l'entendent pas |
| ISO 226:2023 [14] | Seuil d'audition : 78,1 dB SPL à 20 Hz, 68,7 dB à 25 Hz, 37,5 dB à 63 Hz ; applicable aux bandes de bruit d'un tiers d'octave ou plus étroites (note 1) |
| Møller & Pedersen 2004 [25] | Sous 20 Hz environ, le son perd son caractère tonal ; le ressenti corporel (vibration) apparaît 20 à 25 dB au-dessus du seuil d'audition |
| Mesures de téléviseurs et de petites enceintes [26] | Extension dans le grave : 60 Hz est déjà une bonne valeur pour un téléviseur ; les petits haut-parleurs coupent vers 150 Hz |

Elles vont dans le même sens : ce qui n'existe que dans le LFE peut manquer.
Aucune ne donne de tolérance en dB pour le grave perdu au repli. Le critère
d'OP-60 (rester détectable) a été employé un temps. Le repli est maintenant
jugé comme un système, par la tolérance ST 202 telle que l'oreille l'entend
(3.6) : un choix de l'utilisateur, marqué hypothèse, plus sévère que la
détectabilité.

Le repli manuel décrit par Netflix n'est pas simulé : à −10 dB, le LFE y arrive
20 dB sous son niveau de salle, ce qui change peu le résultat.

### 3.9 Autres témoins

**Niveau du LFE face à la façade.** Rapport des énergies sur 20–120 Hz, LFE
compté à +10 dB. Signalé au-delà de +6 dB : le grave dépend alors du réglage du
sub de chaque salle, qui varie. Ce défaut de réglage n'est pas simulé dans le
score ; il est la raison d'être de ce témoin.

**Recouvrement.** Niveau RMS du LFE et de la somme d'écran par bande (30–60,
60–90, 90–120 Hz). Les marques sous le spectre se réchauffent quand les deux
jouent à moins de 10 dB l'un de l'autre dans 60–120 Hz.

## 3 bis. Room Sim : quinze salles, place par place

Onglet « Room Sim » (il remplace l'analyseur ; le score et la frise restent).

**Hors du score.** Room Sim est une fenêtre d'étude : aucune salle n'entre dans
le score ni dans le verdict. Une salle rectangulaire aux parois rigides n'est
pas une salle normalisée, et sa note dépend d'un modèle et d'une géométrie que
la norme ne fixe pas ; le score s'en tient aux systèmes électriques qu'un
cinéma 3.1 conforme admet (§ 3.4). Le calcul ne tourne que lorsque l'onglet
est affiché. Les cases à cocher des versions précédentes ont été retirées.

**Modèle.** Chaque salle est une boîte rectangulaire aux parois rigides,
uniformément amorties. La pression en une place r due à une source r0 est la
somme des modes propres [31] :

`H(r, r0, ω) = Σ ψn(r)·ψn(r0) / (Λn·(ωn² − ω² + 2j·δ·ω))`

avec `ψn = cos(nx·π·x/L)·cos(ny·π·y/W)·cos(nz·π·z/H)`, les fréquences propres de
Rayleigh `fn = (c/2)·√((nx/L)² + (ny/W)² + (nz/H)²)`, `Λn` le produit de 1
(indice nul) ou 1/2, et `δ = 6,91/TR60`. Les modes jusqu'à 200 Hz sont sommés
pour la bande 20–120 Hz. L'écran : trois enceintes derrière la toile, chacune
jouant son propre canal (L, C, R) ; le LFE : deux caissons au pied du mur
avant ; vingt places (5 × 4) dans la zone des sièges, à 1,2 m. Vérifié : le
premier mode axial d'une salle de 10 m tombe bien à c/2L = 17,15 Hz, le
deuxième à 34,3 Hz. Calcul des quinze salles : 0,5 s une fois, puis moins de
1 ms par mise à jour.

**Ce qui est mesuré.** La couleur propre de la salle touche n'importe quel mix
et n'est pas comptée. On garde ce que l'interaction LFE / façade ajoute à
chaque place, par rapport au mix approuvé :

`écart (dB) = 10·log10 [ (P place / P place en puissance) / (P approuvé / P approuvé en puissance) ]`

avec `P place = Σ_ab H_a·conj(H_b)·S_ab` sur L, C, R et LFE (S : matrice
interspectrale du mix, H : chemin de chaque canal jusqu'à la place),
`P place en puissance` la même somme sans les termes croisés entre le LFE et
l'écran (les croisés L / C / R restent), et `P approuvé` / `P approuvé en
puissance` la même chose pour le mix validé (chemins plats). Les termes croisés LFE /
écran sont donc bien comptés, à la place et dans le mix validé : l'écart dit ce que la
salle change à leur effet.

Un LFE décorrélé donne 0 dB à toutes les places de toutes les salles (vérifié).

**Étalonnage et niveau d'écoute.** Chaque salle est étalonnée comme une vraie :
l'écran et les caissons sont réglés chacun pour que leur niveau moyen sur les
places (20–120 Hz) égale celui du mix validé, comme un étalonnage à plusieurs
micros. Chaque place est alors au-dessus ou au-dessous de ce niveau selon ce
que la salle y fait. L'audibilité (seuil ISO 226, dispersion 5 dB) et le
nombre de dB qui doublent la sonie sont pris au niveau réel du grave à cette
place, bosses et creux de la salle compris. L'acoustique de la salle ne dépend
pas du niveau (elle est linéaire) ; ce qui en dépend, c'est ce qu'on en
entend : plus le niveau d'écoute est élevé, plus ses défauts sont audibles.
Mesuré, LFE identique à la façade à −50 dBFS : note moyenne des salles 98 à
70 dB(C), 44 à 90 dB(C).

Chaque place est notée comme un système de lecture (tolérance, doublement de
sonie ISO 226, audibilité) : note de la place = 100 × (1 − pénalité).
**Score de la salle** : la note moyenne des places, comme une moyenne spatiale
sur la zone d'écoute (ST 202 A.3.5 [43]). Dans Dev, on peut la tirer vers le
bas par les pires places,

`score = (1 − w) × moyenne des places + w × moyenne des pires places`

avec par défaut w = 0 (la moyenne simple) et les pires places = 10 % des
places (au moins une). Avec w = 0,25, 17 bonnes places et 3 mauvaises (30 %)
donnent 74,6 au lieu de 89,5 (vérifié).
**Résultat = robustesse du grave × score de la salle / 100**.

**Les quinze salles** sont des exemples représentatifs (dimensions et TR60
typiques), pas des salles mesurées : du couloir vif (18 × 6 × 5 m, 0,9 s) à
l'IMAX traitée (30 × 22 × 16 m, 0,4 s).

**Ce que le modèle apprend.** Les caissons et l'écran étant sur le même mur,
leur écart de phase varie peu d'une place à l'autre. Avec un LFE identique à la
façade et aussi fort, la plupart des places perdent 1 à 4 dB par rapport au
gain « en phase » entendu dans le mix validé, avec 1 à 2 dB d'écart entre places. Un
premier modèle statistique (phase au hasard d'une place à l'autre) annonçait
16 dB d'écart : trop pessimiste pour des caissons sous l'écran, il a été retiré
au profit de cette simulation.

**Limites.** Les salles réelles ne sont pas des boîtes (sol en gradins, murs
évasés, absorption variable avec la fréquence, caissons multiples réglés en
délai par l'installateur).

**Creux contre pics.** Un creux s'entend moins qu'un pic de même taille
(Bücklein 1981 [34]). Dans une salle de cinéma à 85 dBC, avec un bruit rose,
il faut un creux large (Q = 1) de 3,4 dB à 63 Hz, 3,0 dB à 125 Hz, 2,4 dB à
250 Hz et 1,8 dB à 500 Hz pour qu'on l'entende ; un creux étroit doit être
bien plus profond (Q = 10 : 12,8 / 9,3 / 6,5 / 4,8 dB ; Q = 30 : 21 / 15,7 /
13 / 10,6 dB) (Bharitkar, Robinson et Poulain, Dolby, 2016, fig. 7, lue à
±0,5 dB [35]). Un pic large s'entend dès moins de 0,8 dB (Toole et Olive,
repris par Mateljan et coll. 2007 [36]). Dans la note des places de Room
Sim, un creux compte donc comme un écart plus petit de la différence entre
ces deux seuils : 2,6 dB jusqu'à 63 Hz (la valeur de 63 Hz est gardée plus
bas, ce qui compte les creux plutôt trop que pas assez), 2,2 dB à 125 Hz,
entre les deux sur une échelle logarithmique. On prend le seuil d'un creux
large (Q = 1) : nos bandes, de 10 à 30 Hz de large, sont des creux larges,
les trous étroits y sont déjà moyennés. Limite : ces seuils sont mesurés sur
un son tenu ; sur des attaques, un creux étroit redevient aussi audible
qu'un pic (Olive et coll. 1997). Réglage Dev « Creux face aux pics, marge » :
1 = l'écart publié, 0 = un creux compte comme un pic.

### Other systems : ce qui n'est pas du cinéma

Sous les quinze salles, six lignes en violet : des **systèmes qui ne sont
pas du cinéma** (défilé, boutique, événement, télé, casque, ordinateur). Ce
sont des modèles électriques : pas de salle, pas de places, quatre bandes
(25, 40, 70, 100 Hz) à la place des places.

Chaque système est un ensemble de **branches** : les gains de L, C, R et du
LFE. Les branches sommées s'ajoutent dans
l'air (caissons, haut-parleurs proches). Les branches séparées s'entendent à
part (les deux oreilles au casque). Un passe-haut de Butterworth tient lieu de
ce que les haut-parleurs gardent du grave. Lo = L + 0,707 C ;
Ro = R + 0,707 C. Le LFE est omis par tout repli à deux voies.

| Système | Branches | Filtre | Statut |
|---|---|---|---|
| Façade stéréo, subs sur L + R, sans LFE | Lo + Ro, sommés | aucun | repli : sourcé, UIT-R BS.775 [12] ; subs sur Lo + Ro : hypothèse (pratique courante) |
| 5.1 sur une façade, subs + LFE | Lo + Ro + LFE (+10 dB), sommés | aucun | +10 dB : sourcé [9] ; câblage : hypothèse |
| Petites enceintes, sans sub | Lo + Ro, sommés | 2ᵉ ordre, 60 Hz | 2ᵉ ordre : sourcé, l'enceinte close [37] ; 60 Hz : hypothèse |
| Casque | Lo et Ro, chaque oreille à part | aucun | rien de L contre R ne s'annule ; sans LFE : hypothèse (selon le repli) |
| Haut-parleurs de télé | Lo + Ro, sommés | 2ᵉ ordre, 100 Hz | hypothèse |
| Ordinateur portable, tablette | Lo + Ro, sommés | 4ᵉ ordre, 150 Hz | hypothèse |

Pas de téléphone : sous 120 Hz, un téléphone ne joue presque rien. Ce qu'il
en reste, ce sont des harmoniques, hors de la bande analysée (20 à 120 Hz).
Il noterait donc tous les mixes pareil.

**Référence.** Chaque système est comparé à **ses mêmes branches sans rien
d'annulé**. Chaque couple (branche, voie) est un contributeur à son gain. Les
termes croisés ne sont gardés que là où ils s'ajoutent, pour les sorties qui
s'additionnent. Le niveau propre du repli n'est donc pas une faute : un C
replié à −3 dB des deux côtés et sommé revient à 0 dB. Ce qui compte, c'est
ce qui s'annule (L contre R, L ou R contre C) et ce que les haut-parleurs ne jouent pas : le passe-haut n'est
pas dans la référence. Le LFE n'entre dans la référence que pour le système
qui le joue. Sa perte est déjà comptée par la dépendance au LFE (§ 3.6), elle
n'est pas recomptée ici.

Vérifié. Un son à 35 Hz puis à 105 Hz dans L et R, en phase : petites
enceintes −9,5 dB puis −0,5 dB (note 0 puis 100) ; télé −17,9 puis −2,6 dB
(0 puis 73) ; portable −24 puis −12,1 dB (0 et 0). Le grave profond part le
premier, et d'autant plus que le système est petit. L contre R : −24 dB sur
la façade, 0,0 dB au casque.

**Note.** Comme un système de lecture (§ 3.5) : tolérance, doublement de sonie
ISO 226, chaque bande pesée par sa part du grave entendu. Note du système =
100 × (1 − pénalité). Montré dans Room Sim, hors du score : ces lieux ne sont
pas du cinéma 3.1.

**Opposition de phase : un coin à part.** Au cinéma, chaque voie a son
enceinte : L et R en opposition de phase ne s'annulent pas dans l'air de la
même façon, et les systèmes cinéma ne le voient pas. Toute somme le voit :
repli stéréo, façade, téléphone, petites enceintes. Le coin « Voies écran en
opposition de phase », dans la carte Playback Sim, donne bande par bande ce
que perd l'écran une fois sommé face aux mêmes voies sans annulation, la pire
bande et le couple en cause (L / R, L / C ou C / R). Il est montré, **hors du
score** : au cinéma, chaque voie a son enceinte. Seuil d'avertissement 3 dB
(la moitié de la puissance ; un repère d'affichage, pas une valeur de score).

**Seuil de hasard propre à l'écran.** Les corrélations entre L, C et R sont
ramenées à zéro sous le niveau que le hasard seul produirait, comme celles du
LFE. Ce niveau est estimé sur la puissance de l'écran (et non sur le couple
écran / LFE). Sans cela, un mix sans LFE n'aurait aucune corrélation
exploitable entre ses voies d'écran. De même, un écran dont les voies
s'annulent dans leur somme compte comme « du grave présent ». Vérifié : L et R
en opposition (grave de 12 à 180 Hz, C 8 dB plus bas, sans rapport) perdent
12,3 dB à 40 Hz une fois sommés, L / R désigné ; en phase, 0 dB. La façade
stéréo perd 8,4 dB et note 0 (contre 0,0 dB et 100 en phase), sans toucher
au score.

## 4. Cadence d'analyse et inertie d'affichage

**Cadence.** L'analyse tourne dans son propre fil, à la cadence de l'audio : le
moteur reçoit chaque échantillon et s'analyse toutes les 20 ms d'audio
exactement, quelle que soit la taille des blocs de la carte son et quelle que
soit la fréquence d'affichage. Avec une fenêtre de Hann de 0,5, 1 ou 2 s, deux
analyses successives se recouvrent de 96, 98 ou 99 %. Tous les filtres et
calculs sont en double précision ; la carte son fournit du 32 bits flottant.
L'affichage (30 ou 60 Hz) ne touche jamais à l'audio : il lit le dernier état
complet publié par l'analyse, plus ce qui s'est accumulé depuis sa dernière
lecture (transitoires, crêtes des vumètres). Vérifié par les tests : même
résultat au bit près avec des blocs de 1, 517 ou 4 096 échantillons, et aucune
analyse perdue si l'affichage cesse de lire pendant 2 s.

**Mesure et affichage.** La mesure garde ses moyennes propres (Welch) : 150 ms
pour le spectre ; pour les systèmes de lecture et le score, ce qui joue sur la
fenêtre en cours (0,1 s) et la relation de phase écran / LFE sur 1,5 s, puis
l'oreille de Moore dans le temps (3.5 ter) ; « Integration »
pour la corrélation. Tout le reste est de l'affichage et s'applique en aval,
sans toucher aux valeurs mesurées : le curseur « Inertia » (lissage du spectre
affiché, 10 à 600 ms), le filtre décrit ci-dessous, la décroissance de
l'alerte et le maintien des crêtes.

### Inertie d'affichage

Le score n'y passe pas, ni rien de ce qui le compose : le chiffre affiché en
direct, les scores des trois juges, le tableau des systèmes et les deux lignes
du spectre sont les valeurs calculées par le fil d'analyse, celles que lit le
rapport, sans lissage ni hystérésis. Le journal en direct note une observation
par nouveau score (toutes les 0,1 s d'audio), comme l'analyse de fichiers. Le
direct et le rapport donnent donc les mêmes chiffres au même instant, avec les
mêmes réglages ; la fenêtre d'analyse montre et change les réglages du direct
(niveau d'écoute, LFE +10 dB) et ne reprend jamais les sourdines d'écoute. Les
courbes d'affichage (corrélation, niveaux) passent par un filtre qui regarde
depuis combien de temps la valeur reste du même côté de ce qui est affiché :

- elle repasse sans cesse de part et d'autre (elle papillonne) : le filtre est
  lent (constante de temps 1,5 s) et l'affichage se pose sur la moyenne ;
- elle reste du même côté (un vrai changement) : après 0,15 s le filtre
  accélère, et à 0,6 s il tourne à pleine vitesse (0,12 s).

Mesuré : une valeur qui oscille entre 0,1 et 0,9 dix fois par seconde fait
bouger l'affichage de 0,03 ; un saut de 1 à 2 est suivi à 90 % en 0,7 s.

La frise du bas montre les 2 min 30 dernières (une colonne par demi-seconde),
sur une échelle de temps compressée vers le passé (logarithmique, échelle
15 s) : les dernières secondes défilent vite à droite et prennent la plus
grande part de la largeur, les plus anciennes se tassent vers la gauche. Une
forme d'onde blanche discrète, comme dans un DAW, y montre ce qui a été joué
par-dessus les lignes d'alerte : crêtes positives et négatives et cœur RMS des
quatre canaux, 4 points par colonne, amplitude linéaire calée sur la plus
forte crête visible (zoom de 40 dB au plus).
Sa ligne « Robustness » est toujours colorée tant qu'il y a du grave : vert
pour un score de 100, orange à 50, rouge à 0, en dégradé continu.

## 5. Journal horodaté (onglet Log)

**Timecode.** Deux sources :

- **LTC lu sur une entrée** (SMPTE ST 12-1 [38]). C'est l'entrée sur laquelle
  la station envoie son timecode. Le LTC est lu échantillon par échantillon
  dans le flux audio. Codage biphase : une transition à chaque bord de bit,
  une de plus au milieu d'un 1. La période du bit se suit d'elle-même. Les
  80 bits sont repérés par le mot de synchro (0011 1111 1111 1101), lu à
  l'endroit comme à l'envers. La cadence se déduit de l'espacement mesuré
  des trames et du bit de drop frame : 23,976, 24, 25, 29,97 DF ou ND, 30.
  Chaque observation est datée par la dernière trame lue, avancée de l'audio
  analysé depuis. Si le LTC s'arrête plus d'une seconde, rien n'est noté.
- **Horloge de session**, sans LTC. Elle part d'une heure choisie
  (01:00:00:00 par défaut) quand le journal est vidé, et avance avec l'audio
  analysé.

Drop frame : les numéros 00 et 01 sont sautés au début de chaque minute,
sauf toutes les dix minutes (vérifié : 00:00:59;29 puis 00:01:00;02, et la
trame 17982 = 00:10:00;00).

**Ce qui est noté.** Le direct et l'analyse de fichiers notent la même chose,
selon les mêmes règles :

| Événement | S'ouvre | Se ferme |
|---|---|---|
| Alerte de phase, par voie d'écran | alerte au-dessus de 0,25 (même seuil et même mode que la Phase Alert) | sous la moitié |
| Calage du LFE | attaque partagée (ressemblance ≥ réglage Transients) en retard ou en avance d'au moins 2 ms, ou inversée | une série d'attaques à moins de 2 s fait un seul événement (pire écart, nombre) |
| Robustesse basse | score sous 50 | au-dessus de 55 |
| Le grave repose sur le LFE | LFE plus de 6 dB au-dessus de l'écran | sous 5 dB |
| Écran en opposition de phase | perte une fois sommé au-delà de 3 dB | sous 2 dB |

Le même état revenu dans la seconde prolonge l'événement. Un état de moins
de 0,25 s n'est pas noté (les attaques, si). Ces seuils sont des choix
(hypothèses), alignés sur ceux de l'affichage.

**Datation.** Un événement est daté quand SubGUARD le voit. La Phase Alert
moyenne sur son temps d'intégration : une alerte peut commencer jusqu'à ce
temps après sa cause. Les attaques sont datées au pas d'analyse (20 ms).

**Exports.** CSV : début, fin, durée, type, voie, valeur, unité, fréquence,
nombre d'attaques, détail. Marqueurs : une EDL CMX 3600 dont chaque note est
un marqueur, au format que DaVinci Resolve importe (Timeline > Import >
Timeline Markers from EDL), couleur par type. Fichier > Exporter le journal
fait de même. Vérifié sur un journal synthétique : l'alerte de 3 s sur C est
gardée (01:00:02:00 à 01:00:05:00), le passage de 0,1 s sur L est écarté,
trois attaques en retard font un seul événement (pire +14 ms, 3 attaques) ;
l'EDL porte la durée en trames (75 à 25 i/s). LTC écrit puis relu à chaque
cadence, sous un bruit 20 dB plus bas : aucune trame hors séquence, cadence
reconnue (29,97 mesuré 29,969).

## 6. Analyse de fichiers et rapport par bobine

**Ce qui est analysé.** Bouton « Analyser des fichiers », à côté de
« Régie » (ou Fichier). L'analyse s'ouvre dans une fenêtre à part : la
progression, puis le rapport lu directement dans la fenêtre (vue web du
système), avec « Enregistrer le rapport... » pour le garder (HTML, plus un
CSV et une EDL par bobine). Les contrôles dont le seuil est une hypothèse
(LFE au-dessus de 120 Hz, infra) sortent en remarques, pas en défauts. Formats acceptés : WAV, BWF ou AIFF. Une bobine peut être :

- un fichier multicanal : les voies sont prises selon ce que le fichier
  déclare lui-même (`core/ChannelMetadata`), lu dans les blocs du fichier
  (WAV, BWF, RF64, BW64), par ordre de priorité :
  1. les métadonnées **ADM** (bloc `chna`, pistes, et `axml`, UIT-R BS.2076 ;
     BW64, UIT-R BS.2088) : le `speakerLabel` ou le nom de l'audioChannelFormat
     de chaque piste (M+030, M−030, M+000, LFE1 de l'UIT-R BS.2051, ou les
     noms Dolby RoomCentricLeft...), sans `axml` les définitions communes de
     l'UIT-R BS.2094 (AC_00010001 à 04 : gauche, droite, centre, LFE) ; un
     objet n'est pas une voie du lit ;
  2. les noms de pistes **iXML** (TRACK_LIST, INTERLEAVE_INDEX et NAME, écrits
     par les enregistreurs et les stations), y compris un nom qui finit par la
     voie (« Print_L », « Stem C ») ;
  3. le **masque de canaux** WAVE_FORMAT_EXTENSIBLE (un bit par enceinte, les
     voies dans l'ordre des bits). Sans masque, le fichier ne déclare rien :
     aucune disposition par défaut n'est supposée.

  **Contrôle par le contenu** (`core/ChannelGuess`, sur les trois premières
  minutes) : le LFE ne porte rien au-dessus de 120 Hz (UIT-R BS.775 [12]), c'est
  la voie qui a presque toute son énergie sous 120 Hz ; L et R sont la paire la
  plus semblable (corrélation), à moins de 6 dB l'une de l'autre ; C est, parmi
  les autres, la plus semblable à L + R. La proposition est « claire » quand le
  LFE dépasse 80 % sous 120 Hz avec 30 points d'avance et que la paire L / R a
  0,1 de corrélation d'avance (seuils d'une proposition, hypothèse : ils ne
  touchent pas le verdict). Si la déclaration du fichier et le contenu clair ne
  concordent pas (le LFE ailleurs, ou une autre paire L / R), l'app demande,
  avec les deux sous les yeux : niveau de chaque voie et sa part sous 120 Hz.
  Sans déclaration, le contenu propose et l'app demande confirmation. Sur les
  deux extraits de Tapestry (5.1), le contenu retrouve le masque du fichier :
  LFE à 92–94 % sous 120 Hz (la voie suivante 40–51 %), L / R corrélées à
  0,79–0,87.

  Une déclaration ne compte que si elle nomme L, C, R et le LFE une fois
  chacun. Si deux déclarations complètes se contredisent (par exemple des
  noms iXML en ordre film et un masque en ordre WAV), l'app ne choisit pas :
  elle montre la contradiction et demande. Si le fichier ne déclare rien, le
  format choisi dans Source n'est qu'une proposition : l'app demande aussi.
  Deux voies sont prises comme L et R, une comme C. Le
  rapport donne la voie prise pour chacun, et le grave (20–120 Hz, RMS) de
  chacune ; il avertit quand les voies prises pour l'écran n'ont presque pas
  de grave (30 dB sous le LFE, ou sous −90 dBFS) ;
- un fichier mono par voie, nommé ..._L, ..._C, ..._R, ..._LFE (ou SW, SUB,
  séparateur . - ou espace). Les fichiers d'un même préfixe forment une
  bobine.

**Timecode.** Celui du premier échantillon vient de la référence temporelle
BWF (TimeReference, en échantillons depuis minuit). Sans elle, la bobine N
est placée à N:00:00:00, N étant lu dans le nom (« Reel 2 », « R3 ») ou pris
dans l'ordre des fichiers. Le rapport dit lequel.

**Le même calcul que le direct.** Chaque bobine passe par le même moteur, la
même Phase Alert, la même simulation des systèmes de lecture et le même
journal, avec les réglages de l'app au moment du lancement. Le score est
calculé toutes les 0,1 s d'audio, en direct comme ici, par le même code.
Les premières secondes, le temps que les moyennes se remplissent (le temps
d'intégration), ne sont ni notées ni comptées.

**Les réglages de la fenêtre.** La fenêtre d'analyse de fichiers montre le
niveau d'écoute et la case « LFE +10 dB » : ce sont les réglages du direct,
pas une copie. Les changer dans la fenêtre les change en direct, et
inversement ; l'analyse part avec eux.

**Le rapport** (une page HTML dans le style de l'app, fond sombre, plus un
CSV et une EDL de marqueurs par bobine à côté) :

- le verdict du programme (6 ter), puis un tableau de toutes les bobines :
  verdict (le mot, puis en dessous le temps hors tolérance prouvé et le temps
  sous 50 dans l'incertitude), début, durée, temps de grave, score court
  terme moyen, des 10 % pires instants et minimal, temps sous 50, cause
  principale, part du grave dans le LFE, temps d'alerte de phase sur L, C et
  R, événements de calage du LFE, pire antiphase de l'écran, contrôles du
  livrable ;
- pour chaque bobine, la courbe du score seconde par seconde (la plus basse
  de chaque seconde), sur toute la largeur : le trait vert dès 75, orange dès
  50, rouge dessous, lignes 50 et 75 en pointillé, timecode en abscisse ; un
  trou là où il n'y a pas de grave ;
- le résultat intégré (pour information) : le score de chacun des trois
  juges (systèmes de lecture, repli sans LFE, sub décalé) avec son pire cas
  et le grave entendu ; bande par bande, le niveau, la part des auditeurs qui
  l'entendent, l'écran et le LFE à l'écoute et l'écart du repli ; puis
  chaque système de lecture : son écart par bande (en dB, pour information),
  le grave entendu (l'écart que l'oreille de Moore entend, en dB de
  l'échelle de tolérance) et son score. Le score vient de l'oreille sur
  tout le grave, pas d'une bande : un écart de bande n'est jamais qualifié
  d'« audible » ou d'« inaudible » seul ;
- dans le temps : le grave enregistré de chaque voie, le score moyen de
  chacun des trois juges, les systèmes qui ont été le pire cas (durée, plus
  grand écart), les passages hors tolérance (chacun avec début, fin, plus bas
  et pourquoi : chaque juge, sa cause, son score), les contrôles du livrable
  et tous les événements. Un événement « robustesse basse » donne sa cause :
  le juge en cause, le pire système et le grave entendu (par exemple
  « repli sans LFE, grave entendu −13,6 dB »).

Vérifié sur une bobine synthétique de 60 s (graves indépendants de 15 à
150 Hz sur L, C, R, LFE sans rapport, puis copie inversée de C de 20 à
40 s) : une alerte sur C est notée de 01:00:20 à 01:00:43, soit le passage
plus la moyenne ; le pire moment tombe dans ce passage ; rien n'est noté
pendant les 2 premières secondes ; analyse environ 25 fois plus rapide que le
temps réel (une bobine de 20 minutes en moins d'une minute, selon la
machine). Son verdict : échoué, 20 s hors tolérance ; score intégré 100,
pour information (6 ter). Les premières secondes non notées durent le temps de la moyenne de
corrélation ou deux constantes de la moyenne du score (3 s), la plus longue.

## 6 ter. Verdict : réussi, non concluant ou échoué

Le verdict dit si le grave d'une bobine, puis du programme, tient sur chaque
système de lecture d'un cinéma 3.1 conforme. Il ne repose que sur des chiffres
sourcés :

| Élément | Valeur | Statut |
|---|---|---|
| Tolérance | 2 dB au niveau Medium, la référence (SMPTE ST 202, bandes d'octave [43]) | sourcé |
| Ce qui compte | une valeur dont l'auditeur médian entend le grave (seuil du modèle de Moore [56], filtre par filtre ; auditeur médian ISO 28961 [27]) | sourcé |
| Lecture | toutes les 0,1 s, ce qui joue sur la fenêtre d'analyse ; l'oreille suit dans le temps (note puis phrase, Moore [56][57]) ; la relation de phase écran / LFE est estimée sur 1,5 s (variance d'une fenêtre de 3 s, EBU Tech 3341 [47]) | sourcé (oreille) ; convention de mesure (relation) |
| Limite | 50 (une fois arrondi) : le grave entendu dans la tolérance sur chaque système cinéma et bass management, et au repli sans LFE. Orange sous 75 : dans les normes, pas parfait | aucune agrégation ajoutée ; repli jugé par la ST 202 : hypothèse, choix de l'utilisateur |
| Incertitude d'une lecture (1 σ) | 1,35 dB de 20 à 30 Hz, 0,85 dB au plus de 30 à 120 Hz (mesuré 1,33 et 0,83) ; + 0,12 dB d'étalonnage pour un niveau absolu | mesuré (référence temporelle et étalonnage, « Ce qui est vérifié ») |
| Incertitude élargie U | k = 2 (environ 95 %) : 2,7 dB de 20 à 30 Hz, 1,7 dB au-dessus ; dans l'oreille, appliquée à l'excitation de chaque filtre (celle du 20–30 Hz sous 60 Hz) | sourcé : GUM, JCGM 100 [53] |
| Règle de décision | **échoué** : une valeur sous 50 même avec U en sa faveur (non-conformité prouvée, refus avec garde) ; **non concluant** : des valeurs sous 50 mesurées, aucune prouvée ; **réussi** : chaque valeur à 50 ou plus (acceptation simple) | sourcé : JCGM 106 [54] (8.2, 8.3), ISO 14253-1 [55] |

Aucune norme ne dit combien de temps un grave peut sortir de sa tolérance : il
n'y a donc ni percentile, ni moyenne sur la bobine, ni plafond. (Une version
précédente empruntait ces règles à la sonie, EBU R 128 et Tech 3342 : retirée,
ces chiffres n'ont pas de source pour le grave.) Le rapport donne le temps hors
tolérance et le score court terme le plus bas.

**Le direct et le rapport : un seul calcul.** Le score est calculé par le fil
d'analyse, toutes les 0,1 s d'audio, avec les mêmes réglages (niveau, LFE
+10 dB, niveau d'écoute, réglages Dev) pour le direct et pour l'analyse de
fichiers ; l'oreille suit à ce même pas. Le direct affiche ce score, sans
lissage ; le rapport enregistre le même. Les sourdines d'écoute ne touchent
pas l'analyse. Pendant les premières secondes (le temps que les moyennes se
remplissent), pas de score (« -- »). Sans grave, ou sans LFE : 100.

**Pas de LFE, rien à juger.** SubGUARD juge la relation entre l'écran et le
LFE : sans LFE, rien ne peut mal tourner, le score vaut 100 (« pas de LFE : rien
à juger », en direct et dans le rapport). Le LFE compte pour « rien » quand
l'oreille (Moore) ne l'entend pas seul, son filtre le plus entendu sous le seuil
de l'auditeur médian, et qu'il ne peut pas, quelle que soit sa phase (en chaque
point, les amplitudes ajoutées ou opposées), déplacer la sonie du grave entendu
(l'écran seul, avec le LFE, ou la référence) de plus que ne le fait un décalage
de l'excitation par l'incertitude élargie. Un LFE inaudible seul mais qui annule
un grave d'écran entendu (une copie inversée, par exemple) n'est donc pas
« rien » : son effet s'entend, il est jugé. (Une version précédente faisait ce
test bande par bande avec ISO 226 : retirée.)

**L'incertitude de mesure.** Une lecture court terme est une estimation : sur
un bruit, elle s'écarte de la vraie valeur de 1,33 dB (1 σ) de 20 à 30 Hz, où
la fenêtre compte peu de points, et de 0,83 dB au plus au-dessus. Décider d'une
conformité près d'une limite sans tenir compte de l'incertitude est ce que les
règles de décision normalisées (JCGM 106 [54], ISO 14253-1 [55]) encadrent.
Chaque valeur est donc lue trois fois : telle quelle, puis avec ce que
l'oreille entend sur le système (son excitation, filtre par filtre) décalé de
U dans un sens et dans l'autre : la lecture la plus favorable et la moins
favorable. Seule une valeur sous
50 même du côté favorable prouve un refus. Une valeur sous 50 mesurée mais pas
prouvée rend la bobine « non concluant » : la mesure ne peut pas trancher, une
écoute ou une mesure plus longue le peut.

Côté réussite, l'acceptation est simple (la valeur mesurée, JCGM 106, 8.2) et
la conformité n'est pas exigée « prouvée » : de 20 à 30 Hz U vaut 2,7 dB contre
une tolérance de 2 dB (rapport 1,2, bien en dessous des 3 à 4 qui rendent une
mesure apte à prouver une conformité), et même le mix propre d'essai ne
pourrait pas la prouver. Le rapport ne s'en cache pas : il donne le temps sous
50 dans l'incertitude.

**Pour information** : la mesure intégrée. Les matrices interspectrales des
blocs entendus sont moyennées sur toute la bobine (et tout le programme), puis
les systèmes calculés une fois sur cette moyenne. Elle dit ce que fait la
bobine en moyenne, et dilue un passage court : elle ne décide pas du verdict.
Une bobine d'essai où le LFE s'oppose à C pendant 20 s sur 57 (environ 3 dB
d'écart) échoue (20 s hors tolérance) alors que son score intégré vaut 100.

**Le détail dans le rapport** : voir § 6.

## 6 quater. Vecteurs de conformité

Comme l'annexe B d'ISO 532-1 [33] pour la sonie de Zwicker, ou les signaux de
test des EBU Tech 3341 et 3342 pour les sonomètres : un jeu de signaux, le
résultat attendu de chacun et une tolérance. Quiconque génère les mêmes
signaux et les passe dans l'analyse de fichiers avec les réglages par défaut
doit lire le même verdict et un score dans la tolérance. C'est ce qui permet de
dire qu'une implémentation, ou une nouvelle version, mesure comme la
référence.

- **Les signaux** : les 22 signaux de test (`core/TestSignals.cpp`), écrits
  en WAV par `subguard_testfiles` ou joués dans l'app (« Signaux de test
  SubGUARD »). Chacun est précédé d'une seconde de silence.
- **Les valeurs attendues** : `core/Conformance.cpp`, une ligne par signal :
  verdict (réussi, non concluant, échoué, rien à juger) et score intégré (stable, au
  contraire de la valeur court terme la plus basse), à ±1 point (98,9, le fichier 16)
  ou ±2 points (les autres ; rien à juger : 100 exactement). La tolérance couvre les écarts entre
  compilateurs et processeurs, pas un changement de méthode.
- **La vérification** : les tests passent les 22 signaux dans l'analyse de
  fichiers et comparent ; `subguard_testfiles` écrit dans son README, pour
  chaque fichier, le verdict lu et s'il respecte son vecteur.
- **Réglages** : écoute à 85 dB(C), niveau Medium (la référence), LFE à +10 dB dans la bande,
  valeurs Dev par défaut.

Un changement d'algorithme qui déplace un vecteur fait échouer les tests :
c'est soit une erreur, soit un changement voulu, qui doit être daté, expliqué
dans ce document et suivi d'une nouvelle table. Le tableau des valeurs est
dans `docs/FICHIERS_TEST.md` (colonne « Verdict (P10) »).

Ce qui manque pour une certification : des vecteurs tirés de mix réels
(bobines de référence avec un verdict établi par des écoutes), et la même
table pour les trois niveaux de tolérance.

## 6 bis. Contrôles du livrable

Faits pendant l'analyse de fichiers, sur **chaque voie du fichier telle
qu'elle est** (pas sur les sommes de l'analyse), à la fréquence
d'échantillonnage du fichier. Seule une limite **sourcée** fait échouer le
livrable ; le défaut va dans le rapport et dans le journal de la bobine, à
l'endroit du pire moment. Les autres mesures sont données **pour
information**, avec leur référence : aucune norme ne leur donne de limite, et
SubGUARD n'en invente pas.

| Contrôle | Mesure | Limite | Statut |
|---|---|---|---|
| True peak | suréchantillonnage 4×, comme UIT-R BS.1770-4 annexe 2 [39] (filtre : sinus cardinal fenêtré de 48 coefficients, pas la table de la norme) | −1 dBTP | **limite sourcée**, EBU R 128 [40] ; certaines plateformes demandent −2 dBTP |
| Crête du LFE | la même, sur le LFE seul | −1 dBTP | **limite sourcée**, idem |
| Passages à pleine échelle | 3 échantillons de suite ou plus à pleine échelle, comptés | aucune | information : aucune norme ne compte les échantillons écrêtés ; la limite est la crête vraie |
| Composante continue | moyenne de chaque voie sur le fichier | aucune | information : aucune limite de livraison publiée trouvée |
| LFE au-dessus de 120 Hz | Butterworth d'ordre 4 à 120 Hz (passe-haut contre passe-bas), pire seconde où le LFE dépasse −60 dBFS | aucune | information : le LFE ne porte rien au-dessus de 120 Hz (UIT-R BS.775 [12]) et le filtre LFE du cinéma numérique retire 45 dB à 160 Hz, 102 dB à 200 Hz (SMPTE EG 432-2 [49]) ; aucun niveau limite publié. Ce contenu est perdu à la diffusion |
| Infra sous 20 Hz | de 5 Hz (ordre 2, pour ne pas prendre le DC pour de l'infra) à 20 Hz (ordre 4), RMS sur chaque seconde | aucune | information : bande passante des voies principales dès 20 Hz, du LFE dès 15 Hz (UIT-R BS.1548 [50]) ; aucun niveau limite publié |

Filtres : sections de Butterworth du *Audio EQ Cookbook* (R. Bristow-Johnson).

Vérifié sur 10 s de signaux de synthèse. Un fichier propre passe tout. Le même
fichier avec ses défauts : seuls la true peak et la crête du LFE échouent ;
l'écrêtage (placé à la bonne seconde), le DC de 0,5 % sur C, le 200 Hz et le
10 Hz dans le LFE sont mesurés et donnés pour information, avec leur
référence. Un sinus au quart de la fréquence d'échantillonnage,
décalé de 45° et de crête 0,95 (−0,45 dB), a ses échantillons à 0,71 de sa
crête : la crête échantillon lit −3,46 dBFS, le true peak −0,51 dBTP.

## 7. Ta régie : sub et écran au micro (onglet Régie)

Le reste de SubGUARD juge le mix. Cet onglet vérifie la salle où il est
fait : comment le sub et une enceinte écran s'additionnent à la place de
mixage.

**Mesure.** On choisit deux sorties : l'enceinte écran, C, et le sub, par
le chemin du LFE, tels qu'ils sont réglés, processeur compris. On choisit
aussi l'entrée d'un micro de mesure posé à la place de mixage. Chaque sortie
joue un **balayage sinusoïdal exponentiel** de 15 à 600 Hz, 6 s, au niveau
choisi (Farina [41]). Le micro est enregistré dans le même callback audio que
la lecture : les deux sont calés à l'échantillon près, et la latence du
système est la même pour les deux mesures. Le périphérique est ouvert avec
ses sorties le temps de la mesure, puis rendu tel qu'il était.

**Réponses.** L'enregistrement est divisé par le balayage en fréquence
(Y·X* / (|X|² + ε), ε = 10⁻⁴ du maximum) : c'est la réponse impulsionnelle de
la sortie au micro. Les deux réponses sont fenêtrées sur le **même**
intervalle, de 20 ms avant la première arrivée à 500 ms, avec un fondu sur le
dernier quart. Leur décalage reste donc tel qu'il est, salle comprise. On en
tire leurs fonctions de transfert de 20 à 200 Hz, au 1/24 d'octave.

**Ce qui est lu.**

- **La coupure** : là où l'écran et le sub ont le même niveau (lissé au
  tiers d'octave), entre 40 et 160 Hz.
- **La somme actuelle**, sur une octave de part et d'autre :
  Σ|H_écran + H_sub|² face à la somme parfaitement en phase
  Σ(|H_écran| + |H_sub|)², en dB.
- **Le meilleur réglage du sub** : le délai, de −15 à +15 ms par pas de
  0,05 ms, et la polarité qui rendent la somme la plus forte. À égalité, on
  garde le plus petit changement. Le conseil est donné face au système tel
  qu'il est : « garder la polarité » garde celle qu'il a.
- **Les arrivées** (première montée à la moitié de la crête de chaque
  réponse), pour information. Le sub arrive toujours plus tard que ce que dit
  sa distance, à cause de son filtre.

Le conseil se lit en ms et en m (343 m/s). Un délai négatif veut dire avancer
le sub, ou retarder l'écran d'autant. C'est une seule place : il faut en
vérifier quelques-unes.

Vérifié sur une régie simulée : 7 ms de latence ; l'écran à 10 ms, passe-haut
du 2ᵉ ordre à 50 Hz ; le sub à 14 ms, passe-bas du 4ᵉ ordre à 90 Hz, câblé
inversé, avec une réflexion 6 ms plus tard ; un souffle de fond. Résultats :

- arrivée de l'écran 16,5 ms (17 attendus) ;
- coupure trouvée à 58 Hz ;
- somme actuelle −3,6 dB, et le sub « s'additionnerait mieux inversé » ;
- meilleur réglage : polarité gardée, −5,25 ms, somme −0,0 dB ;
- réglé ainsi puis remesuré, plus rien à changer (0,00 ms, somme −0,0 dB).

## Ce qui est vérifié

`tests/EngineTests.cpp` contrôle sur signaux synthétiques : niveaux, repliement,
phase d'un retard connu, taux de fausses alertes sur signaux indépendants,
comportement identique 100 dB plus bas, lecture jusqu'à 5 Hz, modes d'alerte,
retards de transitoires retrouvés à 0,5 ms près, inversion de polarité, et
cohérence entre l'erreur réelle et l'incertitude annoncée.

**Systèmes de lecture contre une référence temporelle.** Le calcul du score
travaille sur des spectres et inter-spectres moyennés, sans refiltrer
l'audio. Il est vérifié contre l'inverse : le même mix (43,7 s de grave
5–160 Hz ; C et LFE en partie communs, LFE 2,5 ms en retard, L et R
indépendants) joué dans chaque système en vrais filtres (biquads : Linkwitz-
Riley, Butterworth d'ordre 8), vrais retards en
échantillons, polarité et gain de +10 dB, puis la puissance de chaque bande
lue sur une seule FFT du signal entier. Sur les 16 systèmes cinéma et bass
management et les quatre bandes (64 comparaisons), l'écart moyen entre les
deux est de 0,13 dB au plus de 30 à 120 Hz, 0,30 dB de 20 à 30 Hz (une
annulation de −8,07 dB y est lue −7,77) : ni biais notable, ni erreur de
convention (le sub en avance de 2,5 ms recale bien un LFE en retard de
2,5 ms). Depuis que la lecture suit ce qui joue (la fenêtre en cours, la
relation de phase sur 1,5 s, 3.5 ter), l'écart moyen est de 0,12 dB au plus de
30 à 120 Hz et de 0,56 dB de 20 à 30 Hz (les annulations profondes y sont lues
environ 0,5 dB moins profondes) ; une lecture isolée s'écarte de 0,83 dB au plus
(1 σ), 1,33 dB de 20 à 30 Hz : c'est l'incertitude du verdict (6 ter).

**L'oreille.** Un son de 1 kHz à 40 dB SPL vaut 1,00 sone ; des sons purs au
seuil ISO 226:2023, de 31,5 à 125 Hz, se lisent à 2 phones ± 2 (le seuil du
modèle) ; le contour de 40 phones à 43,8–45,8 phones (3.5 ter) ; la sonie
partielle sans fond est la sonie ; un son 20 dB sous un voisin dans le même
filtre est masqué ; 0,3 s après la fin d'un son, la sonie long terme garde
environ 70 % de sa valeur (descente 751 ms).

**Niveau absolu.** Une sinusoïde à −20 dBFS RMS dans une voie d'écran se lit
85 dB SPL à 0,12 dB près de 25 à 100 Hz (étalonnage RP 200 [9]) ; le niveau de
chaque bande d'un bruit est celui de sa FFT à 0,4 dB près.

**ISO 226:2023.** Au seuil (2,4 phones), la formule rend exactement les Tf du
tableau 1 ; l'isosonique 40 phones est à 0,15 dB au plus de celle d'ISO
226:2003, dans les 0,6 dB que l'édition 2023 annonce entre les deux ; phones
→ dB → phones est exact (10⁻¹³).

**Interférence, liée ou non.** Sur un LFE 6 dB sous l'écran dont une part ρ
est commune avec lui (ρ = 0, 10, 20, 30 et 60 %), sub inversé, contre la
référence temporelle : à 0,1 dB près dans tous les cas, signaux sans rapport
compris (leur interférence de hasard est mesurée, non effacée).

**Niveau jusqu'aux bords.** Un son pur à −20 dBFS RMS se lit 85 dB SPL à
0,16 dB près de 21 à 118 Hz ; seul le dernier hertz (20 et 119 Hz) perd, par
la résolution de la fenêtre d'une seconde.

**Notation d'un écart, hors score** (autres systèmes et places de Room Sim) :
nulle dans la tolérance quel que soit le niveau, continue au-delà (pas de
saut), 0,5 à un demi-doublement de sonie au-delà de la tolérance, 1 à un
doublement. Le score, lui, suit l'échelle 100 / 75 / 50 / 0 (3.6).

**Vecteurs de conformité** (§ 6 quater) : les 22 signaux de test donnent leur
verdict et leur score attendus.

**Le juge « sub décalé ».** La carte d'excitation, lue avec les intensités qui
l'ont formée, redonne l'excitation directe (0,000 dB d'écart) ; elle est
linéaire (toutes les composantes 1 dB plus fort, chaque filtre 1 dB plus fort).

Moteur de transitoires, sur une scène de type musique (ligne de basse à 55 Hz
dans L, R et le LFE, kick au centre sur le temps, charleston à contretemps,
40 s, 80 kicks et 80 charlestons) :

| Cas | Résultat |
|---|---|
| Attaques du mix trouvées, Release à 10 % | les kicks et la plupart des charlestons ; à 50 % (défaut), les kicks seuls |
| LFE portant le kick 12 ms en retard | 79 attaques dans le LFE, aucun charleston ; décalage médian +12,0 ms (80 % entre +11,6 et +12,4) |
| Kick du LFE à l'heure, ou inversé | 0,0 ms (±0,4) ; polarité inversée reconnue |
| Kick du LFE 6 ms en avance | −6,0 ms (±0,4) |
| Kick 12 dB plus faible sous la même basse, plage ±50 ms | 20 kicks sur 24 reconnus dans le LFE, +12,0 ms |
| Le même, plage ±250 ms | 4 sur 24 : une plage large coûte les coups faibles |
| LFE ne portant que la basse | aucune attaque dans le LFE |

Kick suivi d'une cymbale qui résonne en ondulant de 6 dB, LFE 200 ms en
retard, quatre coups : 4 attaques trouvées, 4 lues « en retard », aucune « en
avance ». Scène musique : 24 attaques (les kicks) avec Release à 50 %, 46
(kicks et charlestons) avec Release à 10 %.

Envoi LFE qui ne ressemble pas à sa source (kick au-dessus de 60 Hz au centre,
coup à 30 Hz dans le LFE 200 ms plus tard) : 4 attaques sur 4 datées, erreur
maximale 2 ms, ressemblance 0,22. Avec une plage de ±50 ms, rien n'est
apparié.

Sur coups isolés : kick retrouvé à 0,5 ms près, y compris à −90 dBFS et avec
un LFE 30 dB plus bas ; boom à 28 Hz sous un fond 60–190 Hz plus fort retrouvé
à ±1,5 ms avec une incertitude annoncée de 4 ms.

Fausses attaques sur un son tenu sans aucun coup, en 2 minutes (hors début
du son) : bruit blanc ou rose, aucune ; grondement grave (sous 90 Hz), 1 à 3.

## Limites

- À 20–30 Hz, l'incertitude élargie d'une lecture (2,7 dB) dépasse la
  tolérance (2 dB) : près de la limite, la mesure ne peut pas trancher et le
  verdict dit « non concluant » (6 ter).
- L'oreille (3.5 ter) : le modèle entend le grave moyen 4 à 6 phones plus fort
  que l'ISO 226 ; sa lecture suit la fenêtre d'analyse (1 s), plus lente que
  l'oreille sous 80 Hz (64 ms) ; « corrélé = même son » est une hypothèse.
- L'analyse porte sur le signal du mix, pas sur l'acoustique d'une salle.
- Les seuils (0,5 ; 2,5σ ; 6 dB ; 4× et 5,5× ; 2,5 ms) sont des choix de conception,
  pas des valeurs normalisées. Ils restent à ajuster sur de vrais mixes.
- Un transitoire qui dépasse à peine le fond dans toutes les vues à la fois
  (moins de 6 dB en crête, moins de ~10 dB dans les bandes graves) peut ne pas
  être détecté comme attaque.
- Une attaque du mix sans grave propre (clic seul à l'écran, corps du coup
  uniquement dans le LFE) est bien comptée « dans le LFE », mais son décalage
  ne peut pas être mesuré : il n'y a rien de commun à corréler.
- Une plage de recherche large (défaut ±250 ms) trouve un LFE très en retard,
  mais perd les coups faibles noyés dans une basse et devient ambiguë quand
  les coups se suivent à moins de la plage. Sur une musique dense, la réduire.
- Le retard d'attaque à attaque est grossier (quelques ms, 2 ms de pas) et ne
  dit rien de la polarité.
- Deux attaques semblables à moins de 370 ms l'une de l'autre : la seconde est
  comparée à un passé qui contient la première, et sa mesure perd en précision.
- Sur un grondement grave tenu, une fausse attaque par minute environ
  subsiste. Elles ne donnent un verdict que si le LFE ressemble au mix.
- Tout en bas (5–15 Hz), la résolution est limitée par la durée de la fenêtre :
  utiliser le mode « Ultra (2 s) » pour cette zone.
- Les surrounds et hauteurs ne sont pas analysés (§ 3.4 bis).
- Le juge « sub décalé » lit chaque niveau de sub à travers les filtres formés
  sur le système à son niveau (3.4) : la pente basse des filtres n'est pas
  recalculée pour 1 à 3 dB.
- Le repli sans LFE est jugé par la tolérance ST 202 : une hypothèse (choix de
  l'utilisateur), la norme étant écrite pour la salle (3.6).
- Les seuils du journal (alerte 0,25 ; LFE 6 dB au-dessus de l'écran ;
  opposition de phase 3 dB) n'ont pas de source : ils ne font qu'ouvrir un
  événement, jamais échouer (§ 5).
- Bords de la bande 20–120 Hz : un son pur pile à 20 Hz est lu 3 dB plus bas
  (la moitié de son lobe tombe sous 20 Hz), à 119 Hz 0,6 dB : la résolution
  d'une fenêtre d'une seconde. De 21 à 118 Hz, 0,16 dB au plus.
- Le niveau de référence est pris à −20 dBFS RMS ; RP 200 le mesure avec un
  appareil à réponse moyenne, ce qui donne environ 0,6 dB d'écart [9] (A.6).
- Les systèmes de lecture sont des modèles électriques ; l'acoustique d'une
  salle n'est pas simulée. Voir 3.8 pour ce qui est établi et ce qui est supposé.

## Références

1. P. D. Welch, « The use of fast Fourier transform for the estimation of power
   spectra », *IEEE Trans. Audio Electroacoust.*, vol. 15, 1967.
2. G. C. Carter, C. H. Knapp, A. H. Nuttall, « Estimation of the
   magnitude-squared coherence function via overlapped fast Fourier transform
   processing », *IEEE Trans. Audio Electroacoust.*, vol. 21, 1973.
3. J. S. Bendat, A. G. Piersol, *Random Data: Analysis and Measurement
   Procedures*, Wiley.
4. L. Kish, *Survey Sampling*, Wiley, 1965 (taille d'échantillon effective).
5. A. Klapuri, « Sound onset detection by applying psychoacoustic knowledge »,
   *Proc. IEEE ICASSP*, 1999.
6. J. P. Bello et al., « A tutorial on onset detection in music signals »,
   *IEEE Trans. Speech Audio Process.*, vol. 13, 2005.
7. C. H. Knapp, G. C. Carter, « The generalized correlation method for
   estimation of time delay », *IEEE Trans. Acoust., Speech, Signal Process.*,
   vol. 24, 1976.
8. G. C. Carter, « Coherence and time delay estimation », *Proc. IEEE*,
   vol. 75, 1987.
9. SMPTE RP 200:2012, *Relative and Absolute Sound Pressure Levels for
   Motion-Picture Multichannel Sound Systems* (§ 5.7 : +10 dB dans la bande ;
   § 6 : 85 dB(C) ; annexe A.4 : polarité du sub ; le « +3 dB » du § 5.8
   concerne la *bass extension* du film optique, pas le LFE).
10. SMPTE, *TC-25CSS B-Chain Frequency and Temporal Response Analysis of
    Theatres and Dubbing Stages*, 2014.
11. A. J. Hill, M. O. J. Hawksford, P. Newell, « Enhanced Wide-Area
    Low-Frequency Sound Reproduction in Cinemas », *J. Audio Eng. Soc.*, 2016.
12. UIT-R BS.775, *Multichannel stereophonic sound system with and without
    accompanying picture*, annexe sur le canal LFE.
13. Dolby Laboratories, *Dolby Digital Professional Encoding Guidelines* et
    *5.1-Channel Production Guidelines*.
14. ISO 226:2023, *Acoustics — Normal equal-loudness-level contours*
    (remplace l'édition 2003 ; formules (1) et (2), table 1, notes 1 à 3).
15. G. Leembruggen, P. Newell, « Why does cinema sound quality mostly fail to
    realise its potential? », *Proc. Institute of Acoustics*, 2015.
16. E. Zwicker, H. Fastl, *Psychoacoustics: Facts and Models*, Springer
    (seuils différentiels de niveau).
17. AES Technical Document TD1009 (recommandations sur le canal LFE et les
    downmix automatiques).
18. ATSC A/52, *Digital Audio Compression (AC-3, E-AC-3)*, traitement du
    downmix deux canaux.
19. EBU Tech 3343, *Guidelines for Production of Programmes in accordance with
    EBU R 128* ; UIT-R BS.1770.
20. Netflix, *Sound Mix Specifications & Best Practices*.
21. S. Fan, E. Kuo, S. Shah, M. Bosi, « Transient Detection Methods for Audio
    Coding », AES 155th Convention, Express Paper 131, 2023.
22. T. Darwen, *AudioLib — Transient Detection*,
    github.com/tmdarwen/AudioLib (Documentation/TransientDetection.md).
23. B. Zackay, E. O. Ofek, A. Gal-Yam, « Proper Image Subtraction — Optimal
    Transient Detection, Photometry, and Hypothesis Testing », *Astrophys. J.*,
    vol. 830, 2016.
24. O. Springer, E. O. Ofek, B. Zackay et al., « Translient: Detecting
    Transients Resulting from Point-source Motion or Astrometric Noise »,
    *Astron. J.*, 2024 (arXiv:2403.09771) ; code : github.com/ofersp/translient.
25. H. Møller, C. S. Pedersen, « Hearing at low and infrasonic frequencies »,
    *Noise & Health* 6(23), 37–57 (2004).
26. RTINGS, méthodes de mesure « Low-Frequency Extension » des téléviseurs et
    barres de son.
27. ISO 28961:2012, *Acoustics — Statistical distribution of hearing
    thresholds of otologically normal persons in the age range from 18 years
    to 25 years under free-field listening conditions*.
28. ISO 389-7:2019, *Acoustics — Reference zero for the calibration of
    audiometric equipment — Part 7: Reference threshold of hearing under
    free-field and diffuse-field listening conditions*.
29. B. R. Glasberg, B. C. J. Moore, « Derivation of auditory filter shapes from
    notched-noise data », *Hearing Research*, vol. 47, 1990.
30. Pedersen & Marquardt, 2009 : écart-type des seuils d'audition de l'ordre
    de 5 dB aux basses fréquences. Relevé par une recherche, texte non
    consulté (source secondaire).
31. H. Kuttruff, *Room Acoustics*, CRC Press (fréquence de Schroeder,
    statistique du champ réverbéré, somme des modes, amortissement des modes
    d'une salle rectangulaire en fonction de l'admittance des parois).
32. Y. Suzuki, H. Takeshima, K. Kurakata, « Revision of ISO 226 "Normal
    Equal-Loudness-Level Contours" from 2003 to 2023 edition: the background
    and results », *Acoust. Sci. & Tech.* 45(1), 2024.
33. ISO 532-1:2017, *Acoustics — Methods for calculating loudness — Part 1:
    Zwicker method*, et son programme normatif (annexe A.4) et ses signaux de
    validation (annexe B), publiés à standards.iso.org/iso/532/-1/ed-1/en
    (relation entre sonie et niveau d'isosonie : 10 phones par doublement à
    partir de 40 phones, `LN = 40·(N + 0,0005)^0,35` en dessous, fonction
    `f_sone_to_phon`).
34. R. Bücklein, « The audibility of frequency response irregularities »,
    *JAES* 29(3), 126–131 (1981).
35. S. Bharitkar, C. Robinson, A. Poulain, « Equalization of spectral dips
    using detection thresholds », AES 140th Convention, Paris, 2016,
    paper 9493.
36. I. Mateljan, H. Weber, A. Doric, « Detection of audible resonances »,
    3rd Congress of the Alps Adria Acoustics Association, Graz, 2007 (d'après
    F. E. Toole, S. E. Olive, « The modification of timbre by resonances »,
    *JAES* 36(3), 1988) ; S. E. Olive et coll., « The detection thresholds of
    resonances at low frequencies », *JAES* 45(3), 1997.
37. R. H. Small, « Closed-box loudspeaker systems, Part I: Analysis », *JAES*
    20(10), 798–808 (1972).
38. SMPTE ST 12-1, *Time and Control Code* (code temporel longitudinal :
    80 bits, codage biphase, mot de synchro, drop frame).
39. UIT-R BS.1770-4, *Algorithms to measure audio programme loudness and
    true-peak audio level*, annexe 2 (true peak par suréchantillonnage 4×).
40. EBU R 128, *Loudness normalisation and permitted maximum level of audio
    signals* (crête vraie maximale −1 dBTP).
41. A. Farina, « Simultaneous measurement of impulse response and distortion
    with a swept-sine technique », AES 108th Convention, Paris, 2000,
    paper 5093.
42. SMPTE RP 2096-1:2017, *Cinema Sound System Baseline Setup and
    Calibration* (§ 6 et 8.6 : LFE ±3 dB de 25 à 120 Hz, au moins 24 dB/octave
    au-dessus, coupe-bas optionnel de 12 dB/octave sous 25 Hz ; § 7.11 : LFE
    aligné en polarité et en phase sur le centre ; § 8.1 : les creux dus à une
    annulation ne s'égalisent pas).
43. SMPTE ST 202:2010, *Dubbing Stages (Mixing Rooms), Screening Rooms and
    Indoor Theaters — B-Chain Electroacoustic Response* (§ 6.3 : canal sub plat
    à ±3 dB de 25 à 120 Hz, coupure à 120 Hz extrêmement raide ; annexe A.2 :
    la bonne polarité donne le plus de grave en somme ; A.6 : les écarts larges,
    à faible Q, comptent plus que les étroits).
44. F. E. Toole, « The Measurement and Calibration of Sound Reproducing
    Systems », *J. Audio Eng. Soc.* 63(7/8), 512–541 (2015).
45. T. Mouterde, S. Moulin, N. Epain, E. Corteel, « On the perception of
    time-alignment between full-range speakers and subwoofers for sound
    reinforcement », AES International Conference on Acoustics & Sound
    Reinforcement, Le Mans, 2024, paper 8.
46. TASA (Trailer Audio Standards Association), *The TASA Standard*, révision
    2015 et annexe Dolby Atmos (2018) : −20 dBFS = 85 dB(C) par canal ; canaux
    additionnés en puissance, comme dans le champ réverbéré d'une salle.
47. EBU Tech 3341, *Loudness Metering: "EBU Mode" metering to supplement
    loudness normalisation in accordance with EBU R 128* (sonie court terme
    sur 3 s, mise à jour à 10 Hz au moins ; signaux de test de conformité).
48. EBU Tech 3342, *Loudness Range: a measure to supplement EBU R 128
    loudness normalization* (valeurs court terme, porte absolue à −70 LUFS,
    porte relative à −20 LU, percentiles 10 et 95 ; signaux de test).
49. SMPTE EG 432-2:2006, *Digital Source Processing — D-Cinema Low Frequency
    Effects (LFE) Channel Audio Characteristics* (réponse de référence du
    LFE : −3 dB à 125 Hz, −45 dB à 160 Hz, −102 dB à 200 Hz).
50. UIT-R BS.1548, *User requirements for audio coding systems for digital
    broadcasting* (bande passante : voies principales 20–20 000 Hz, LFE
    15–120 Hz).
51. Free TV Australia, *Operational Practice OP-60: Multi-Channel Sound Track
    Down-Mix and Up-Mix*, Issue 3, novembre 2014 (§ 4 : ce qui s'entend en 5.1
    doit rester détectable dans le downmix 2.0, hors LFE ; § 14 : les downmix
    ne contiennent pas le LFE).
52. TV Technology, « What About the Sub-bass? », 22 mai 2007 (LFE de Dolby
    Digital : « sending any critical information not just to the LFE
    channel, since all consumers may not hear it » ; le LFE disparaît du
    downmix stéréo).

53. JCGM 100:2008, *Évaluation des données de mesure — Guide pour l'expression
    de l'incertitude de mesure* (GUM), 6.3 : incertitude élargie U = k u, k = 2
    pour environ 95 %.
54. JCGM 106:2012, *Évaluation des données de mesure — Le rôle de l'incertitude
    de mesure dans l'évaluation de la conformité* : acceptation simple (8.2),
    bandes de garde, refus avec garde (8.3).
55. ISO 14253-1:2017, *Spécification géométrique des produits — Vérification
    par la mesure — Partie 1 : règles de décision pour la vérification de la
    conformité ou de la non-conformité à une spécification* : zones de
    conformité, de non-conformité et d'incertitude.

56. B. C. J. Moore, B. R. Glasberg, A. Varathanathan, J. Schlittenlacher, « A
    loudness model for time-varying sounds incorporating binaural inhibition »,
    *Trends in Hearing* 20, 2016, 1-16 (lu en entier) : structure du modèle,
    filtres à partir de 48 Hz, inhibition binaurale, sonie court et long terme.
57. B. C. J. Moore, M. Jervis, L. Harries, J. Schlittenlacher, « Testing and
    refining a loudness model for time-varying sounds incorporating binaural
    inhibition », *J. Acoust. Soc. Am.* 143, 2018, 1504-1513 (non lu : ses
    constantes de temps, 22 / 30 ms et 99 / 751 ms, sont celles du code [58]).
58. M. Slaney, J. Hsiao, *LoudnessModel* (tvl2018.py, transfer_functions.py),
    traduction Python du code MATLAB du laboratoire de Cambridge, vérifiée contre
    lui, licence BSD (github.com/MalcolmSlaney/LoudnessModel) : toutes les
    constantes et tables de l'oreille.
59. B. C. J. Moore, « Development and current status of the "Cambridge"
    loudness models », *Trends in Hearing* 18, 2014 (lu) : seuil absolu et
    masqué à 0,003 sone (2 phones) ; ségrégation perceptive non modélisée.
60. D. Ward, *Applications of Loudness Models in Audio Engineering*, thèse de
    doctorat, Birmingham City University, 2017 (lue, chap. 3) : équations de
    sonie partielle de Moore, Glasberg et Baer 1997 (*J. Audio Eng. Soc.* 45,
    224-240, non lu), éq. 3.73 à 3.80, et polynôme de k (éq. 3.76).
61. Ecma International, *ECMA-418-2 : Psychoacoustic metrics for ITT
    equipment — Part 2 (models based on human perception)*, 4ᵉ édition, juin
    2025 (lue, clause 5 et clause 8 ; gratuite) : modèle d'audition de Sottek,
    sonie, banc de filtres de 53 bandes de 0,5 à 26,5 Bark_HMS.


## Niveau du LFE et réglages

**Case « LFE +10 dB ».** Elle s'applique partout : spectre, alertes, systèmes
de lecture et score. Cochée (défaut), le LFE compte 10 dB plus fort qu'un canal
d'écran, comme en salle [9]. Décochée, il est pris tel qu'enregistré.

**Panneau « Dev ».** Les paramètres du score y restent réglables, pour
l'étude : tolérances des trois niveaux, poids d'un sub en retard ou en avance,
plafond de la dépendance au LFE, poids de la dépendance au niveau, et pour
Room Sim le poids des pires places et la marge des creux. Leurs valeurs par
défaut sont sourcées, sauf le plafond de dépendance (hypothèse, 3.8 ter) ;
« Valeurs par défaut » les remet. Le tableau ISO 226 du panneau (niveau,
phones, dB pour doubler, par bande) est donné pour information.
