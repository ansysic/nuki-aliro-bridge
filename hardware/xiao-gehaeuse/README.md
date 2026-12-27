# Wall case for the XIAO and an 18650 cell

![Preview](Vorschau_holz.png)

48.6 × 91.8 × 25.5 mm. A dark tray (*Wanne*) and a lid (*Deckel*) made of wood filament that snaps in.

- `XIAO-18650-Holz.step`: both parts for CAD programs and slicers
- `modell_holz.py`: the model, needs [CadQuery](https://github.com/CadQuery/cadquery). Running it writes the STEP file and the STL files for printing.

**Known weak spot:** the small spring hook that holds the board (`hook` in `modell_holz.py`) broke off on the first print. It is only 1.15 mm thick and bends across the print layers. Make it stronger before printing, or insert the board very carefully.

The case does not replace a protection circuit at the cell.
