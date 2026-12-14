# Erzeugt den Schaltplan (SVG/PDF/PNG): pip install schemdraw; python schaltplan_v1.py [ausgabeordner]
import schemdraw, schemdraw.elements as elm
schemdraw.config(fontsize=11, lw=1.2)
d = schemdraw.Drawing(show=False)

def gnd(at): d.add(elm.Ground().at(at))

# ---------- Versorgung ----------
d.add(elm.Label().at((0,1.8)).label('Versorgung 13 V → 3,3 V', loc='right', fontsize=13))
src = d.add(elm.Dot(open=True).at((0,-0.5)).label('13 V\n(7806 IN)', loc='left'))
f = d.add(elm.FuseIEC().right().label('F1\nPTC 250 mA'))
vin = d.add(elm.Dot())
d.add(elm.Line().right(1))
u1 = d.add(elm.Ic(pins=[elm.IcPin(name='VIN', pin='1', side='left'),
                         elm.IcPin(name='GND', pin='2', side='bottom'),
                         elm.IcPin(name='VOUT', pin='3', side='right')],
                   w=3.4, h=1.6).anchor('VIN').theta(0))
d.add(elm.Label().at((u1.center[0], u1.center[1]+1.3)).label('U1  TPSM84203EAB'))
gnd(u1.GND)
d.add(elm.Capacitor().at(vin.start).down().label('C3\n10 µF / 50 V\nX7R', loc='bottom'))
gnd(d.here)
d.add(elm.Line().at(u1.VOUT).right(1))
o1 = d.add(elm.Dot())
d.add(elm.Line().right(2))
o2 = d.add(elm.Dot())
d.add(elm.Line().right(1))
d.add(elm.Vdd().label('+3V3'))
d.add(elm.Capacitor().at(o1.start).down().label('C5\n47 µF\n10 V X5R', loc='bottom')); gnd(d.here)
d.add(elm.Capacitor().at(o2.start).down().label('C6\n47 µF\n10 V X5R', loc='bottom')); gnd(d.here)
d.add(elm.Dot(open=True).at((0,-4)).label('GND\n(7806 Mitte)', loc='left'))
gnd((0,-4))

# ---------- ESP32-C3 SuperMini ----------
X0, Y0 = 20, -1
d.add(elm.Label().at((X0-2, 1.8)).label('ESP32-C3 SuperMini (Draufsicht, USB-C oben)', loc='right', fontsize=13))
left  = ['5','6','7','8','9','10','20','21']
right = ['5V','G','3.3','4','3','2','1','0']
pins = []
for n in reversed(left):  pins.append(elm.IcPin(name=('GPIO'+n) if n not in () else n, pin='L%d'%(left.index(n)+1), side='left', anchorname='L'+n))
for n in reversed(right): pins.append(elm.IcPin(name=(n if not n.isdigit() else 'GPIO'+n), pin='R%d'%(right.index(n)+1), side='right', anchorname='R'+n.replace('.','')))
mcu = d.add(elm.Ic(pins=pins, w=6.5, pinspacing=0.8, edgepadW=.5).at((X0, Y0)).anchor('L5').theta(0))
d.add(elm.Label().at((mcu.center[0], mcu.center[1]+4.0)).label('U2  ESP32-C3 SuperMini   [USB-C]'))
def tag(at, name, direction='left'):
    t = elm.Tag().at(at).label(name)
    d.add(getattr(t, direction)(1.5))
d.add(elm.Line().at(mcu.L7).left(1.2)); d.add(elm.Tag(width=1.6).left().label('HR_OUT'))
d.add(elm.Line().at(mcu.L10).left(1.2)); d.add(elm.Tag(width=1.6).left().label('REED'))
d.add(elm.Line().at(mcu.L8).left(0.6)); d.add(elm.Label().label('Onboard-LED', loc='left'))
d.add(elm.Line().at(mcu.L9).left(0.6)); d.add(elm.Label().label('BOOT-Taste', loc='left'))
for n in ['5','6','20','21']: d.add(elm.NoConnect().at(getattr(mcu,'L'+n)))
for n in ['2','1']: d.add(elm.NoConnect().at(getattr(mcu,'R'+n)))
d.add(elm.Line().at(mcu.R3).right(1.2)); d.add(elm.Tag(width=1.9).right().label('H2_EN'))
d.add(elm.Line().at(mcu.R4).right(1.2)); d.add(elm.Tag(width=1.9).right().label('HR_UART'))
d.add(elm.NoConnect().at(mcu.R5V)); d.add(elm.Label().at(mcu.R5V).label('      frei lassen', loc='right'))
d.add(elm.Line().at(mcu.R0).right(1.2)); d.add(elm.Tag(width=1.6).right().label('WIPER'))
d.add(elm.Line().at(mcu.RG).right(1.2)); d.add(elm.Tag(width=1.6).right().label('GND'))
d.add(elm.Line().at(mcu.R33).right(1.2)); d.add(elm.Tag(width=1.6).right().label('+3V3'))

# ---------- ESP32-H2 SuperMini (HF-Empfänger, seitlich angeklappt) ----------
X2 = 35
d.add(elm.Label().at((X2-2, 1.8)).label('ESP32-H2 SuperMini (Draufsicht, USB-C oben)', loc='right', fontsize=13))
hl = ['13','TX','RX','0','1','2','3','4','5']
hr = ['5V','GND','3V3','14','13','12','11','10','9']
hp = []
for i, n in reversed(list(enumerate(hl))): hp.append(elm.IcPin(name=(n if not n.isdigit() else 'GPIO'+n), pin='L%d'%(i+1), side='left', anchorname='HL%d'%(i+1)))
for i, n in reversed(list(enumerate(hr))): hp.append(elm.IcPin(name=(n if not n.isdigit() else 'GPIO'+n), pin='R%d'%(i+1), side='right', anchorname='HR%d'%(i+1)))
h2 = d.add(elm.Ic(pins=hp, w=6.5, pinspacing=0.8, edgepadW=.5).at((X2, mcu.L5[1])).anchor('HL1').theta(0))
d.add(elm.Label().at((h2.center[0], mcu.center[1]+4.0)).label('U3  ESP32-H2 SuperMini   [USB-C]'))
d.add(elm.Line().at(h2.HR2).right(1.2)); d.add(elm.Tag(width=1.6).right().label('GND'))
d.add(elm.Line().at(h2.HR3).right(1.2)); d.add(elm.Tag(width=1.6).right().label('+3V3'))
d.add(elm.Line().at(h2.HR4).right(1.2)); d.add(elm.Tag(width=1.9).right().label('HR_UART'))
d.add(elm.Label().at((h2.HR4[0]+3.4, h2.HR4[1])).label('UART-TX 115200', loc='right', fontsize=9))
for i in [1,5,6,7,8,9]: d.add(elm.NoConnect().at(getattr(h2,'HR%d'%i)))
for i in range(1,10): d.add(elm.NoConnect().at(getattr(h2,'HL%d'%i)))
d.add(elm.Tag(width=1.9).at((X2-1.2, Y0-7.8)).left().label('H2_EN'))
d.add(elm.Line().at((X2-1.2, Y0-7.8)).right(0.6)); d.add(elm.Label().label('EN = RST-Tasterpad des H2 (nicht die GND-Seite),\nseparater Draht, Open-Drain vom C3', loc='right', fontsize=9))
d.add(elm.Label().at((X2-1.5, Y0-10.0)).label('Linke Reihe: keine Stifte bestücken.\nRechte Reihe: nur Pos. 2–4 (GND, 3V3, GPIO14)\nauf C3 Pos. 2–4 (G, 3.3, GPIO4) stecken.\n5V nicht verbinden.', loc='right', fontsize=9))

# ---------- Eingänge ----------
Y = -9.5
d.add(elm.Label().at((0,Y+3.6)).label('Abgriffe am COM-Stecker der Cockpit-Platine', loc='right', fontsize=13))
# Reed
d.add(elm.Dot(open=True).at((0,Y)).label('weiß\n(Reed, 3,9 V offen)', loc='left'))
d.add(elm.ResistorIEC().right().label('R1\n10 k'))
n = d.add(elm.Dot())
d.add(elm.Line().right(2.5)); d.add(elm.Tag(width=1.6).right().label('REED'))
d.add(elm.Schottky().at(n.start).up(2).label('D1 SS34\n(Ring → +3V3)', loc='bottom', ofst=0.3)) ; d.add(elm.Vdd().label('+3V3'))
d.add(elm.Line().at(n.start).right(1.2)); d.add(elm.Capacitor().down().label('C1\n10 nF', loc='bottom')); gnd(d.here)
d.add(elm.Dot(open=True).at((0,Y-2.5)).label('braun\n(Reed GND)', loc='left')); gnd((0,Y-2.5))

# Schleifer / Pot+
d.add(elm.Dot(open=True).at((13,Y)).label('blau\n(Schleifer\n0,14–2,71 V)', loc='left'))
d.add(elm.ResistorIEC().right().label('R2\n10 k'))
n = d.add(elm.Dot())
d.add(elm.Line().right(2.5)); d.add(elm.Tag(width=1.6).right().label('WIPER'))
d.add(elm.Capacitor().at(n.start).down().label('C2\n100 nF', loc='bottom')); gnd(d.here)
d.add(elm.Label().at((21.5,Y-1.8)).label('kein Teiler, keine Last am Poti\n(ADC hochohmig, absolute Spannung)', loc='right', fontsize=9))
d.add(elm.Label().at((15.5,Y-4.5)).label('grün (Pot+): nicht anschließen', loc='right', fontsize=10))
d.add(elm.Dot(open=True).at((13,Y-4.5)).label('gelb\n(Pot−)', loc='left')); gnd((13,Y-4.5))

# HF-Ausgang
d.add(elm.Label().at((0,Y-6.2)).label('HF-Ausgang zum Kettler', loc='right', fontsize=13))
d.add(elm.Tag(width=1.6).at((1.6,Y-7.5)).left().label('HR_OUT'))
d.add(elm.ResistorIEC().at((1.6,Y-7.5)).right().label('R4\n1 k'))
d.add(elm.Dot(open=True).label('E-PULSE\n(Signalpin, parallel zur Klinke)', loc='right'))

d.add(elm.Label().at((0,Y-10.4)).label('Kettler-Garmin-Bridge · Schaltplan v1 · 14.12.2026 · Motor (rot/schwarz) und Trimmpoti (grau/orange) nicht anschließen', loc='right', fontsize=9))
d.add(elm.Label().at((0,Y-11)).label('Netze mit gleichem Namen (Fähnchen, +3V3, Masse) sind verbunden. GND/Masse = Kettler-GND (7806 Mitte, Reed braun, Pot− gelb).', loc='right', fontsize=9))
import sys, os; out = sys.argv[1] if len(sys.argv) > 1 else '.'
for ext in ('svg', 'pdf'): d.save(os.path.join(out, 'schaltplan_v1.' + ext))
d.save(os.path.join(out, 'schaltplan_v1.png'), dpi=110)
