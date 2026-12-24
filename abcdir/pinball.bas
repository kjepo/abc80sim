10 REM *** PINBALL for ABC80 *** wedge flippers
20 REM Z=left flipper  M or -=right flipper  SPACE=both / plunger
30 DIM T%(5%),O%(35%),O1%(35%),O2%(35%),O3%(35%),K1%(8%)
40 W%=1% : IF PEEK(472%)=80% THEN W%=2%
50 C9%=20%*W%+1% : C8%=C9%+1% : H=0 : G%=2%
60 RANDOMIZE
70 RESTORE 5100 : N7%=18%*W%-2% : J%=0%
72 FOR I%=1% TO 9% : READ Y7%,X7% : FOR K%=0% TO W%-1% : O%(J%)=Y7% : O%(J%+1%)=X7%*W%+K%
73 O2%(J%)=Y7% : O2%(J%+1%)=(37%-X7%)*W%+K% : J%=J%+2% : NEXT K% : NEXT I% : J%=0%
75 FOR I%=1% TO 9% : READ Y7%,X7% : FOR K%=0% TO W%-1% : O1%(J%)=Y7% : O1%(J%+1%)=X7%*W%+K%
76 O3%(J%)=Y7% : O3%(J%+1%)=(37%-X7%)*W%+K% : J%=J%+2% : NEXT K% : NEXT I%
80 FOR I%=0% TO 8% : READ K1%(I%) : NEXT I%
100 ; CHR$(12%)
110 ; "      * * *  P I N B A L L  * * *"
120 ; : ; " Keep the ball in play with the"
130 ; " flippers and score points:"
140 ; : ; "   bumpers      100"
150 ; "   slingshots    10"
160 ; "   targets      500"
170 ; "   bank of 3   2500 bonus"
180 ; : ; "   Z         left flipper"
190 ; "   M or -    right flipper"
200 ; "   SPACE     both flippers"
210 ; "   hold SPACE and let go to launch"
220 ; : ; " Press any key to start "; : POKE 65013%,0% : GET A$
300 REM --- new game
310 S=0 : B1%=1% : G1%=0% : Z%=1% : P%=37% : Q%=67% : M1%=0%
320 GOSUB 1000
330 FOR I%=0% TO 5% : T%(I%)=1% : GOSUB 2450 : NEXT I%
400 REM --- new ball
410 IF G1% THEN GOSUB 2350
420 GOSUB 2650 : P%=37% : Q%=67% : X%=P%*256%+128% : Y%=Q%*256%+128%
430 U%=0% : V%=0% : Z%=1% : GOSUB 2600 : GOSUB 1300
440 M$="SPACE = LAUNCH" : GOSUB 1350
450 P9%=0% : P8%=-1%
460 K%=INP(56%) AND 223%
470 IF K%<>128% THEN 510
480 P9%=P9%+4% : IF P9%>255% THEN P9%=255%
490 IF P9%/32%<>P8% THEN P8%=P9%/32% : ; CUR(15%,C8%) STRING$(P8%+1%,61%);
500 GOTO 460
510 IF P9%=0% THEN 460
520 IF P9%<180% THEN P9%=180%
530 V%=-P9%+RND*40 : Z%=0% : N%=0% : M$="" : GOSUB 1350 : OUT 6%,9% : M1%=3%
540 ; CUR(15%,C8%) SPACE$(9%);
600 REM --- main loop
610 K%=INP(56%) AND 223%
620 L%=(K%=218%) OR (K%=128%) : R%=(K%=205%) OR (K%=141%) OR (K%=128%)
630 IF L%<>F1% THEN GOSUB 2000
640 IF R%<>F2% THEN GOSUB 2100
650 IF M1% THEN M1%=M1%-1% : IF M1%=0% THEN OUT 6%,0%
660 IF P%<36% OR V%>=0% THEN V%=V%+G% : IF V%>255% THEN V%=255%
670 X1%=X%+U% : Y1%=Y%+V% : A%=X1%/256% : B%=Y1%/256%
680 IF A%<>P% OR B%<>Q% THEN 700
690 X%=X1% : Y%=Y1% : N%=N%+1% : IF N%<400% THEN 610
695 N%=0% : IF F1% OR F2% THEN 610
697 U%=RND*300-150 : V%=-200% : GOTO 610
700 IF B%>69% THEN 3000
710 C%=DOT(B%,A%*W%) : D%=0% : E%=0%
720 IF A%<>P% THEN D%=DOT(Q%,A%*W%)
730 IF B%<>Q% THEN E%=DOT(B%,P%*W%)
740 IF C% OR (D% AND E%) THEN 790
750 CLRDOT Q%,P%*W% : SETDOT B%,A%*W%
760 IF W%=2% THEN CLRDOT Q%,P%*2%+1% : SETDOT B%,A%*2%+1%
770 P%=A% : Q%=B% : X%=X1% : Y%=Y1% : N%=0%
780 IF G1%=0% AND P%<34% THEN GOSUB 2300
785 GOTO 610
790 GOSUB 1500 : IF Z% THEN 400
792 N%=N%+1% : IF N%<300% THEN 610
795 GOTO 695
900 REM --- draw line (Y5%,X5%)-(Y6%,X6%)
910 D5%=Y6%-Y5% : D6%=X6%-X5% : N5%=ABS(D5%) : IF ABS(D6%)>N5% THEN N5%=ABS(D6%)
920 IF N5%=0% THEN N5%=1%
930 FOR I5%=0% TO N5% : Y7%=Y5%+D5%*I5%/N5% : X7%=X5%+D6%*I5%/N5% : GOSUB 970 : NEXT I5%
940 RETURN
970 SETDOT Y7%,X7%*W% : IF W%=2% THEN SETDOT Y7%,X7%*2%+1%
975 RETURN
980 CLRDOT Y7%,X7%*W% : IF W%=2% THEN CLRDOT Y7%,X7%*2%+1%
985 RETURN
1000 REM --- draw table
1010 ; CHR$(12%); : FOR I%=0% TO 23% : ; CUR(I%,0%) CHR$(151%); : NEXT I%
1020 RESTORE 5000 : READ N9%
1030 FOR J9%=1% TO N9% : READ Y5%,X5%,Y6%,X6% : GOSUB 900 : NEXT J9%
1040 L%=0% : R%=0% : F1%=-1% : F2%=-1% : GOSUB 2000 : GOSUB 2100
1050 FOR I%=0% TO 23% : ; CUR(I%,C9%) CHR$(135%); : NEXT I%
1060 ; CUR(1%,C8%) "P I N B A L L"; : ; CUR(3%,C8%) "SCORE";
1070 ; CUR(6%,C8%) "BALL"; : ; CUR(9%,C8%) "HIGH SCORE";
1080 ; CUR(18%,C8%) "Z      LEFT"; : ; CUR(19%,C8%) "M -    RIGHT";
1090 ; CUR(20%,C8%) "SPACE  BOTH"; : ; CUR(21%,C8%) "       LAUNCH";
1100 RETURN
1300 REM --- score, ball, high score
1310 ; CUR(4%,C8%) S; : ; CUR(7%,C8%) B1%; : ; CUR(10%,C8%) H;
1320 RETURN
1350 REM --- message line
1360 ; CUR(13%,C8%) M$; SPACE$(16%-LEN(M$));
1370 RETURN
1500 REM --- collision: find the pixel we hit
1510 H1%=B% : H2%=A%
1520 IF E% THEN H2%=P%
1530 IF D% THEN H1%=Q% : H2%=A%
1540 IF P%>35% AND Q%>65% THEN Z%=1% : RETURN
1550 IF H1%>11% AND H1%<23% THEN 1600
1560 IF H1%>43% AND H1%<52% THEN 1700
1565 IF H1%>21% AND H1%<35% AND (H2%=3% OR H2%=34%) THEN 1750
1570 REM bounce off a wall, normal from the 8 neighbours
1572 N1%=0% : N2%=0%
1574 IF DOT(Q%-1%,(P%-1%)*W%) THEN N1%=N1%+1% : N2%=N2%+1%
1575 IF DOT(Q%-1%,P%*W%) THEN N2%=N2%+1%
1576 IF DOT(Q%-1%,(P%+1%)*W%) THEN N1%=N1%-1% : N2%=N2%+1%
1577 IF DOT(Q%,(P%-1%)*W%) THEN N1%=N1%+1%
1578 IF DOT(Q%,(P%+1%)*W%) THEN N1%=N1%-1%
1579 IF DOT(Q%+1%,(P%-1%)*W%) THEN N1%=N1%+1% : N2%=N2%-1%
1580 IF DOT(Q%+1%,P%*W%) THEN N2%=N2%-1%
1581 IF DOT(Q%+1%,(P%+1%)*W%) THEN N1%=N1%-1% : N2%=N2%-1%
1585 IF N1%=0% AND N2%=0% THEN U%=-U%/2% : V%=-V%/2% : GOTO 1800
1590 S1%=U%*N1%+V%*N2%
1592 IF S1%>=0% THEN 1597
1594 T1%=S1%*8%/(5%*(N1%*N1%+N2%*N2%))
1596 U%=U%-T1%*N1% : V%=V%-T1%*N2% : GOTO 1800
1597 IF E% THEN V%=-V%/2%
1598 IF D% THEN U%=-U%/2%
1599 U%=U%+N1%*16% : V%=V%+N2%*16% : GOTO 1800
1600 REM bumpers
1610 IF ABS(H1%-13%)<2% AND ABS(H2%-12%)<2% THEN Y8%=13% : X8%=12% : GOTO 1650
1620 IF ABS(H1%-13%)<2% AND ABS(H2%-25%)<2% THEN Y8%=13% : X8%=25% : GOTO 1650
1630 IF ABS(H1%-21%)<2% AND ABS(H2%-18%)<2% THEN Y8%=21% : X8%=18% : GOTO 1650
1640 GOTO 1570
1650 U%=(P%-X8%)*120%+RND*40-20 : V%=(Q%-Y8%)*120%
1660 S=S+100 : OUT 6%,3% : M1%=4% : GOSUB 1300 : GOTO 1800
1700 IF Q%>50% THEN 1570
1710 IF H2%>4% AND H2%<10% AND P%>=H2% THEN U%=170% : V%=-130% : GOTO 1730
1720 IF H2%>27% AND H2%<33% AND P%<=H2% THEN U%=-170% : V%=-130% : GOTO 1730
1725 GOTO 1570
1730 S=S+10 : OUT 6%,9% : M1%=2% : GOSUB 1300 : GOTO 1800
1750 REM drop targets
1755 J%=(H1%-22%)/5% : IF H1%-22%-5%*J%>1% THEN 1570
1760 I%=J% : IF H2%=34% THEN I%=J%+3%
1765 IF T%(I%)=0% THEN 1570
1770 T%(I%)=0% : GOSUB 2450 : S=S+500 : OUT 6%,1% : M1%=4% : U%=-U%/2%
1775 J%=I%/3%*3% : IF T%(J%)+T%(J%+1%)+T%(J%+2%) THEN 1790
1780 S=S+2500 : M$="BANK BONUS!" : GOSUB 1350
1785 FOR I%=J% TO J%+2% : T%(I%)=1% : GOSUB 2450 : NEXT I%
1790 GOSUB 1300
1800 REM keep speed below one pixel per step
1805 IF ABS(U%)<12% THEN U%=RND*60-30
1810 IF U%>255% THEN U%=255%
1820 IF U%<-255% THEN U%=-255%
1830 IF V%>255% THEN V%=255%
1840 IF V%<-255% THEN V%=-255%
1850 RETURN
2000 REM --- left flipper (wedge): pixels y,x in O%() down, O1%() up
2010 IF L% THEN 2040
2020 F1%=0% : FOR I%=0% TO N7% STEP 2% : CLRDOT O1%(I%),O1%(I%+1%) : SETDOT O%(I%),O%(I%+1%) : NEXT I% : GOTO 2090
2040 F1%=-1% : IF Z% THEN 2060
2045 D1%=P%-10% : IF D1%<0% OR D1%>8% THEN 2060
2050 IF Q%<57%-D1%/2% OR Q%>61%+D1%/2% THEN 2060
2055 GOSUB 2650 : Q%=K1%(D1%) : Y%=Q%*256%+128% : V%=-240%+D1%*6%
2058 U%=30%+D1%*22%+RND*30-15 : OUT 6%,9% : M1%=2%
2060 FOR I%=0% TO N7% STEP 2% : CLRDOT O%(I%),O%(I%+1%) : SETDOT O1%(I%),O1%(I%+1%) : NEXT I%
2090 IF Z%=0% THEN GOSUB 2600
2095 RETURN
2100 REM --- right flipper: mirror image, O2%() down, O3%() up
2110 IF R% THEN 2140
2120 F2%=0% : FOR I%=0% TO N7% STEP 2% : CLRDOT O3%(I%),O3%(I%+1%) : SETDOT O2%(I%),O2%(I%+1%) : NEXT I% : GOTO 2190
2140 F2%=-1% : IF Z% THEN 2160
2145 D1%=27%-P% : IF D1%<0% OR D1%>8% THEN 2160
2150 IF Q%<57%-D1%/2% OR Q%>61%+D1%/2% THEN 2160
2155 GOSUB 2650 : Q%=K1%(D1%) : Y%=Q%*256%+128% : V%=-240%+D1%*6%
2158 U%=-30%-D1%*22%-RND*30+15 : OUT 6%,9% : M1%=2%
2160 FOR I%=0% TO N7% STEP 2% : CLRDOT O2%(I%),O2%(I%+1%) : SETDOT O3%(I%),O3%(I%+1%) : NEXT I%
2190 IF Z%=0% THEN GOSUB 2600
2195 RETURN
2300 REM --- close the plunger lane gate
2310 G1%=1% : FOR Y7%=11% TO 13% : X7%=49%-Y7% : GOSUB 970 : NEXT Y7% : RETURN
2350 REM --- open the gate
2360 G1%=0% : FOR Y7%=11% TO 13% : X7%=49%-Y7% : GOSUB 980 : NEXT Y7% : RETURN
2450 REM --- draw drop target I%
2455 J%=I%/3% : Y7%=22%+5%*(I%-3%*J%) : X7%=3%+31%*J%
2460 IF T%(I%)=0% THEN 2480
2470 GOSUB 970 : Y7%=Y7%+1% : GOSUB 970 : RETURN
2480 GOSUB 980 : Y7%=Y7%+1% : GOSUB 980 : RETURN
2600 SETDOT Q%,P%*W% : IF W%=2% THEN SETDOT Q%,P%*2%+1%
2610 RETURN
2650 CLRDOT Q%,P%*W% : IF W%=2% THEN CLRDOT Q%,P%*2%+1%
2660 RETURN
3000 REM --- ball lost
3010 GOSUB 2650 : M$="BALL LOST" : GOSUB 1350 : OUT 6%,11%
3020 FOR I%=1% TO 400% : NEXT I% : OUT 6%,0% : M1%=0%
3030 IF B1%<3% THEN B1%=B1%+1% : GOTO 400
3040 IF S>H THEN H=S
3050 GOSUB 1300 : M$="GAME OVER" : GOSUB 1350
3060 ; CUR(15%,C8%) "SPACE=PLAY Q=QUIT";
3070 POKE 65013%,0% : GET A$
3080 IF A$="Q" OR A$="q" THEN 3100
3090 ; CUR(15%,C8%) SPACE$(17%); : GOTO 300
3100 OUT 6%,0% : POKE 65013%,0% : ; CHR$(12%); : END
5000 DATA 27
5010 DATA 1,8,1,33,1,8,7,2,1,33,7,39
5020 DATA 7,2,52,2,7,39,70,39,14,35,70,35,68,36,68,38
5030 DATA 52,2,60,10,52,35,60,27
5040 DATA 44,5,51,5,44,6,51,9,51,5,51,9
5050 DATA 44,32,51,32,44,31,51,28,51,28,51,32
5060 DATA 13,11,13,13,12,12,14,12,13,24,13,26,12,25,14,25
5070 DATA 21,17,21,19,20,18,22,18
5080 DATA 59,10,61,10,59,11,61,11,60,12,60,13
5090 DATA 59,27,61,27,59,26,61,26,60,25,60,24
5100 REM left flipper pixels y,x: only when down, only when up
5110 DATA 61,12,61,13,62,13,61,14,62,14,62,15,62,16,63,16,63,17
5120 DATA 59,12,58,13,59,13,58,14,59,14,58,15,57,16,58,16,57,17
5130 REM ball row after a flipper kick, by distance from the pivot
5140 DATA 58,58,58,57,57,57,56,56,56
