package vmtest;

import java.util.Calendar;
import java.util.Date;

public class CalendarFields {
  public static void main(String[] args) throws InterruptedException {
    long before = System.currentTimeMillis();
    Calendar calendar = Calendar.getInstance();
    long fromCalendar = calendar.getTime().getTime();
    long fromDate = new Date().getTime();
    long after = System.currentTimeMillis();
    System.out.println(before > 1700000000000L && before <= fromCalendar &&
                       fromCalendar <= fromDate && fromDate <= after);
    Thread.sleep(20);
    System.out.println(System.currentTimeMillis() > after);
    long[] samples = {-1L, 0L, 951827696789L, 4107542400000L};
    int[] fields = {Calendar.YEAR, Calendar.MONTH, Calendar.DAY_OF_MONTH, Calendar.DAY_OF_WEEK,
                    Calendar.AM_PM, Calendar.HOUR, Calendar.HOUR_OF_DAY, Calendar.MINUTE, Calendar.SECOND,
                    Calendar.MILLISECOND};
    for (int i = 0; i < samples.length; ++i) {
      calendar.setTime(new Date(samples[i]));
      System.out.println(calendar.getTime().getTime());
      for (int j = 0; j < fields.length; ++j) System.out.println(calendar.get(fields[j]));
    }
  }
}
