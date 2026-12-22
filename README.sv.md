[English](README.md) | **Svenska**

# Klotter

Rita ovanpå vad som helst på skärmen i Windows. Litet, gratis och utan konto. Ren C++/Win32 som sover helt när inget händer.

![Exempel på streck, former, överstrykning och text](skarmbild.png)

## Verktygsfältet och menyn

![Klotters verktygsfält med pennan vald, och menyn under de tre prickarna](toolbar.png)

## Installera

Ladda ner `Klotter-Setup.exe` från [senaste versionen](../../releases/latest) och kör den. Inga administratörsrättigheter behövs.
Välj språk när installern startar. Du kan byta senare under **…** → *Språk*. Klotter hamnar i Startmenyn och avinstalleras som vanligt under Inställningar → Appar.

Filen är inte signerad, så Windows SmartScreen kan varna. Välj *Mer information* → *Kör ändå* om du litar på den.

## Kortkommandon

Alla kan ändras under **…** längst ner i verktygsfältet.

| Tangenter | Gör |
|---|---|
| Ctrl+Skift+1 | Visa/dölj bläck |
| Ctrl+Skift+2 | Muspekare (klick går igenom bläcket) |
| Ctrl+Skift+3 / 4 / 5 | Penna / överstrykning / sudd |
| Ctrl+Skift+6 / 8 / 7 | Ångra / gör om / rensa |
| Ctrl+Skift+L / A / R / E / T | Linje / pil / rektangel / ellips / text |
| Ctrl+Skift+W / B | Whiteboard / blackboard |
| Ctrl+Skift+F | Tonande bläck |
| Ctrl+Skift+PrtSc | Skärmbild (dra ett område, klicka för hela skärmen) |
| Ctrl+Skift+0 | Visa/dölj verktygsfältet |
| Ctrl+Skift+9 | Förra färgen |
| Alt+Skift+1–6 | Snabbfärger |

## Begränsningar

- Syns inte över spel i exklusiv helskärm. Använd fönsterläge utan ram.
- En penna eller ett finger åt gången. Penntryck och touch är inte testade på riktig hårdvara.

## Bygga själv

```powershell
winget install MartinStorsjo.LLVM-MinGW.UCRT
winget install JRSoftware.InnoSetup
powershell -ExecutionPolicy Bypass -File build.ps1
```

Det kompilerar, kör självtestet och lägger installern i `dist`.

## Licens

[MIT](LICENSE)
