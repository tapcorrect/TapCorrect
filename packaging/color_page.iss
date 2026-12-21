// The installer's "Color" page: the color of the word Space takes, with a
// preview of the suggestion bar that follows every click. Included into the
// [Code] section of PredictiveInput.iss after the tables installer.ps1 has
// the tray app write (TablesFile): the colors, the default and the bar's
// look are the app's own, so the installer keeps no copies of them.

const
  // Drawn this many times larger, then shrunk: smooth round corners.
  Oversampling = 4;
  HALFTONE = 4;
  SRCCOPY = $00CC0020;

function SetStretchBltMode(DC: THandle; Mode: Integer): Integer;
  external 'SetStretchBltMode@gdi32.dll stdcall';
function StretchBlt(Dest: THandle; X, Y, W, H: Integer; Src: THandle; SrcX, SrcY, SrcW, SrcH: Integer; Rop: Cardinal): BOOL;
  external 'StretchBlt@gdi32.dll stdcall';

var
  ColorPage: TWizardPage;
  ColorButtons: array of TBitmapButton;
  ColorName: TNewStaticText;
  StrongCheck: TNewCheckBox;
  PreviewImage: TBitmapImage;
  ChosenColor: Integer;

// The current Windows accent as a TColor; False if Windows has none.
function WindowsAccent(var Color: Integer): Boolean;
var
  Value: Cardinal;
begin
  Result := RegQueryDWordValue(HKCU, 'Software\Microsoft\Windows\DWM', 'AccentColor', Value);
  if Result then
    Color := Integer(Value and $FFFFFF);
end;

// The colors a choice gives, as HighlightColors::Resolve does.
procedure ResolveColor(Index: Integer; Strong: Boolean; var Fill, Text: Integer);
var
  Accent, R, G, B: Integer;
begin
  Text := BarText;
  Fill := ColorSoft[Index];
  if Strong then
    Fill := ColorStrong[Index];
  if Strong and (Index <> 0) then
    Text := $FFFFFF;
  if (Index = AccentColorIndex) and WindowsAccent(Accent) then
  begin
    R := Accent and $FF;
    G := (Accent shr 8) and $FF;
    B := (Accent shr 16) and $FF;
    if Strong then
    begin
      Fill := Accent;
      if G * 5 + R * 2 + B > 8 * 128 then
        Text := BarText;
    end
    else
      Fill := (R + (255 - R) * 3 div 4) or ((G + (255 - G) * 3 div 4) shl 8) or
        ((B + (255 - B) * 3 div 4) shl 16);
  end;
end;

function MakeRect(Left, Top, Right, Bottom: Integer): TRect;
begin
  Result.Left := Left;
  Result.Top := Top;
  Result.Right := Right;
  Result.Bottom := Bottom;
end;

// Shrinks the enlarged drawing onto a bitmap of its own size.
procedure Shrink(Large, Target: TBitmap);
begin
  SetStretchBltMode(Target.Canvas.Handle, HALFTONE);
  StretchBlt(Target.Canvas.Handle, 0, 0, Target.Width, Target.Height,
    Large.Canvas.Handle, 0, 0, Large.Width, Large.Height, SRCCOPY);
end;

procedure DrawSwatch(Target: TBitmap; Size, Index: Integer; Strong, Chosen: Boolean);
var
  Large: TBitmap;
  Fill, Text, Inset, F: Integer;
begin
  F := Oversampling;
  Target.Width := Size;
  Target.Height := Size;
  Large := TBitmap.Create;
  try
    Large.Width := Size * F;
    Large.Height := Size * F;
    Large.Canvas.Brush.Color := clWindow;
    Large.Canvas.FillRect(MakeRect(0, 0, Large.Width, Large.Height));
    if Chosen then
    begin
      Large.Canvas.Pen.Color := $C06700;
      Large.Canvas.Pen.Width := ScaleX(2) * F;
      Large.Canvas.RoundRect(ScaleX(1) * F, ScaleX(1) * F, Large.Width - ScaleX(1) * F, Large.Height - ScaleX(1) * F,
        ScaleX(16) * F, ScaleX(16) * F);
    end;
    ResolveColor(Index, Strong, Fill, Text);
    Inset := ScaleX(5) * F;
    Large.Canvas.Pen.Color := $9C9696;
    Large.Canvas.Pen.Width := F;
    Large.Canvas.Brush.Color := Fill;
    Large.Canvas.RoundRect(Inset, Inset, Large.Width - Inset, Large.Height - Inset, ScaleX(12) * F, ScaleX(12) * F);
    Shrink(Large, Target);
  finally
    Large.Free;
  end;
end;

// The bar as the text service draws it, above a line of typed text.
procedure DrawPreview(Target: TBitmap; Width, Height, Index: Integer; Strong: Boolean);
var
  Large: TBitmap;
  Words: array of String;
  Widths, Lefts: array of Integer;
  Typed: String;
  I, X, F, Fill, Text, BarLeft, BarTop, BarWidth, BarHeight, LineHeight, TextTop: Integer;
begin
  F := Oversampling;
  ResolveColor(Index, Strong, Fill, Text);
  Words := [CustomMessage('PreviewTyped'), CustomMessage('PreviewMiddle'), CustomMessage('PreviewRight')];
  Typed := CustomMessage('PreviewText');
  Target.Width := Width;
  Target.Height := Height;
  Target.Canvas.Font.Name := 'Segoe UI';
  Target.Canvas.Font.Size := BarPointSize;
  LineHeight := Target.Canvas.TextHeight('Ag');
  SetArrayLength(Widths, 3);
  SetArrayLength(Lefts, 3);
  BarWidth := 0;
  for I := 0 to 2 do
  begin
    Widths[I] := Target.Canvas.TextWidth(Words[I]) + 2 * ScaleX(BarPaddingX);
    if Widths[I] < ScaleX(BarMinSegmentWidth) then
      Widths[I] := ScaleX(BarMinSegmentWidth);
    BarWidth := BarWidth + Widths[I];
  end;
  BarHeight := LineHeight + 2 * ScaleY(BarPaddingY);
  BarTop := (Height - BarHeight - ScaleY(BarMargin) - LineHeight) div 2;
  TextTop := BarTop + BarHeight + ScaleY(BarMargin);
  // Centered above the end of the typed text, where the caret is.
  X := (Width - Target.Canvas.TextWidth(Typed)) div 2;
  BarLeft := (Width - BarWidth) div 2;
  X := X - Target.Canvas.TextWidth(Typed) div 2;

  Large := TBitmap.Create;
  try
    Large.Width := Width * F;
    Large.Height := Height * F;
    Large.Canvas.Brush.Color := $F9F7F7;
    Large.Canvas.FillRect(MakeRect(0, 0, Large.Width, Large.Height));
    Large.Canvas.Pen.Width := F;
    Large.Canvas.Pen.Color := BarBorder;
    Large.Canvas.Brush.Color := BarBackground;
    Large.Canvas.RoundRect(BarLeft * F, BarTop * F, (BarLeft + BarWidth) * F, (BarTop + BarHeight) * F,
      2 * ScaleX(BarCornerRadius) * F, 2 * ScaleX(BarCornerRadius) * F);
    Lefts[0] := BarLeft;
    Lefts[1] := Lefts[0] + Widths[0];
    Lefts[2] := Lefts[1] + Widths[1];
    Large.Canvas.Brush.Color := Fill;
    Large.Canvas.FillRect(MakeRect(Lefts[1] * F, (BarTop + 1) * F, Lefts[2] * F, (BarTop + BarHeight - 1) * F));
    Large.Canvas.Brush.Color := BarDivider;
    for I := 1 to 2 do
      Large.Canvas.FillRect(MakeRect(Lefts[I] * F, (BarTop + 1) * F, (Lefts[I] + 1) * F, (BarTop + BarHeight - 1) * F));
    Shrink(Large, Target);
  finally
    Large.Free;
  end;

  Target.Canvas.Brush.Style := bsClear;
  for I := 0 to 2 do
  begin
    Target.Canvas.Font.Color := BarText;
    if I = 1 then
      Target.Canvas.Font.Color := Text;
    Target.Canvas.TextOut(Lefts[I] + (Widths[I] - Target.Canvas.TextWidth(Words[I])) div 2,
      BarTop + ScaleY(BarPaddingY), Words[I]);
  end;
  Target.Canvas.Font.Color := BarText;
  Target.Canvas.TextOut(X, TextTop, Typed);
  // The caret.
  X := X + Target.Canvas.TextWidth(Typed) + 1;
  Target.Canvas.Brush.Style := bsSolid;
  Target.Canvas.Brush.Color := BarText;
  Target.Canvas.FillRect(MakeRect(X, TextTop + ScaleY(1), X + ScaleX(1), TextTop + LineHeight - ScaleY(1)));
end;

procedure ShowChosenColor();
var
  I: Integer;
begin
  for I := 0 to GetArrayLength(ColorButtons) - 1 do
  begin
    DrawSwatch(ColorButtons[I].Bitmap, ColorButtons[I].Width - 4, I, StrongCheck.Checked, I = ChosenColor);
    ColorButtons[I].Invalidate;
  end;
  ColorName.Caption := ColorNames[ChosenColor];
  // White has no strong version.
  StrongCheck.Enabled := ChosenColor <> 0;
  DrawPreview(PreviewImage.Bitmap, PreviewImage.Width, PreviewImage.Height, ChosenColor, StrongCheck.Checked);
  PreviewImage.Invalidate;
end;

procedure ColorButtonClick(Sender: TObject);
begin
  ChosenColor := TBitmapButton(Sender).Tag;
  ShowChosenColor();
end;

procedure StrongCheckClick(Sender: TObject);
begin
  ShowChosenColor();
end;

procedure CreateColorPage(AfterID: Integer);
var
  I, Size: Integer;
  Note: TNewStaticText;
begin
  ColorPage := CreateCustomPage(AfterID, CustomMessage('ColorCaption'), CustomMessage('ColorDescription'));
  Size := ScaleX(38);
  SetArrayLength(ColorButtons, GetArrayLength(ColorNames));
  for I := 0 to GetArrayLength(ColorNames) - 1 do
  begin
    ColorButtons[I] := TBitmapButton.Create(ColorPage);
    ColorButtons[I].Parent := ColorPage.Surface;
    // The button keeps two pixels around the picture for the focus frame.
    ColorButtons[I].SetBounds(I * (Size + ScaleX(6)), 0, Size + 4, Size + 4);
    ColorButtons[I].Caption := ColorNames[I];
    ColorButtons[I].Hint := ColorNames[I];
    ColorButtons[I].ShowHint := True;
    ColorButtons[I].Cursor := crHand;
    ColorButtons[I].Tag := I;
    ColorButtons[I].OnClick := @ColorButtonClick;
  end;
  ColorName := TNewStaticText.Create(ColorPage);
  ColorName.Parent := ColorPage.Surface;
  ColorName.Left := ScaleX(4);
  ColorName.Top := Size + ScaleY(8);
  StrongCheck := TNewCheckBox.Create(ColorPage);
  StrongCheck.Parent := ColorPage.Surface;
  StrongCheck.SetBounds(ScaleX(4), ColorName.Top + ScaleY(24), ColorPage.SurfaceWidth - ScaleX(4), ScaleY(20));
  StrongCheck.Caption := CustomMessage('ColorStrong');
  StrongCheck.Checked := DefaultColorStrong;
  Note := TNewStaticText.Create(ColorPage);
  Note.Parent := ColorPage.Surface;
  Note.Caption := CustomMessage('ColorNote');
  Note.Top := ColorPage.SurfaceHeight - Note.Height;
  Note.Left := ScaleX(4);
  PreviewImage := TBitmapImage.Create(ColorPage);
  PreviewImage.Parent := ColorPage.Surface;
  PreviewImage.SetBounds(0, StrongCheck.Top + StrongCheck.Height + ScaleY(10), ColorPage.SurfaceWidth,
    Note.Top - ScaleY(8) - (StrongCheck.Top + StrongCheck.Height + ScaleY(10)));
  ChosenColor := DefaultColorIndex;
  ShowChosenColor();
  StrongCheck.OnClick := @StrongCheckClick;
end;

// Shown only when this user has no color setting yet: every start of the
// tray app saves one, so an update never asks and never changes it.
function HasColorSetting(): Boolean;
begin
  Result := RegValueExists(HKCU, 'Software\PredictiveInput', 'HighlightColor');
end;

procedure SaveChosenColor();
var
  Strong: Cardinal;
begin
  Strong := 0;
  if StrongCheck.Checked then
    Strong := 1;
  RegWriteDWordValue(HKCU, 'Software\PredictiveInput', 'HighlightColor', ChosenColor);
  RegWriteDWordValue(HKCU, 'Software\PredictiveInput', 'HighlightStrong', Strong);
end;
