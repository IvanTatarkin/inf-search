# Обновление оглавления и конвертация отчётов reports\*.docx в PDF через MS Word (COM).
$dir = $PSScriptRoot
$word = New-Object -ComObject Word.Application
$word.Visible = $false
try {
    Get-ChildItem $dir -Filter *.docx | Where-Object { $_.Name -notlike '~$*' } | ForEach-Object {
        $pdf = [IO.Path]::ChangeExtension($_.FullName, ".pdf")
        $doc = $word.Documents.Open($_.FullName)
        foreach ($toc in $doc.TablesOfContents) { $toc.Update() }   # заполнить содержание
        $doc.Save()
        $doc.SaveAs2($pdf, 17)   # 17 = wdFormatPDF
        $doc.Close($false)
        Write-Host "PDF: $pdf"
    }
} finally {
    $word.Quit()
}
