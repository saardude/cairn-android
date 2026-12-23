# The second screen

On a device with a second screen, such as the AYN Thor, the lower one shows what Aava carries while the upper one shows the mountain. It follows the game by itself; the tabs switch by hand. The controller stays with the game when you touch it.

| Tab | Shows | You can tap |
|---|---|---|
| Climb | clock and weather, health, food, water, warmth, fingers, rope left, Climbot | Drink, Light, Rest, Piton, Chalk, Save |
| Bag | the backpack as in the game | items, and what the game allows with them |
| Route | the line you climbed, with saves and falls | |
| Camp | cooking, sleep, tape, medicine, weather | what the game allows at that moment |

Behind **...** at the right of the tabs:
- **Always show everything**, or only when the game would show it
- **Clean upper screen**: hides the bars that the lower screen already shows
- **Off**
- **Picture**: Original, Smooth or Smooth+, while you play

It shows nothing the game would not tell you, and every action keeps its button on the controller. On the wall it is there for glancing.

Not tested yet: tapping Piton, Chalk and Save on a wall; Use, Throw away, Sort, compost, the flask and handing things over in the bag; Sleep, Tape, Medicine, Wait and Climbot in camp. Dragging items in the bag is not possible.

All text and icons come from your own copy of the game. The screen is drawn by `CompanionView.java`; `runtime/companion_android.c` reads the values and carries out the taps.
