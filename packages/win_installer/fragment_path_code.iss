[Code]

const
  EnvironmentKey = 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment';

// Case-insensitive, with or without a trailing backslash
function PathNeedsFolder(Folder: string): Boolean;
var
  Path: string;
begin
  if not RegQueryStringValue(HKEY_LOCAL_MACHINE, EnvironmentKey, 'Path', Path) then
  begin
    Result := True;
    exit;
  end;
  Path := ';' + AnsiUppercase(Path) + ';';
  Folder := AnsiUppercase(RemoveBackslashUnlessRoot(Folder));
  Result := (Pos(';' + Folder + ';', Path) = 0) and (Pos(';' + Folder + '\;', Path) = 0);
end;

procedure RemoveFolderFromPath(Folder: string);
var
  Path, Upper, Entry: string;
  Start: Integer;
begin
  if not RegQueryStringValue(HKEY_LOCAL_MACHINE, EnvironmentKey, 'Path', Path) then
    exit;
  Path := ';' + Path + ';';
  Folder := RemoveBackslashUnlessRoot(Folder);

  repeat
    Upper := AnsiUppercase(Path);
    Entry := ';' + AnsiUppercase(Folder) + '\;';
    Start := Pos(Entry, Upper);
    if Start = 0 then
    begin
      Entry := ';' + AnsiUppercase(Folder) + ';';
      Start := Pos(Entry, Upper);
    end;
    if Start > 0 then
      Delete(Path, Start, Length(Entry) - 1);
  until Start = 0;

  Path := Copy(Path, 2, Length(Path) - 2);
  RegWriteExpandStringValue(HKEY_LOCAL_MACHINE, EnvironmentKey, 'Path', Path);
end;
